**English** | [中文](README.zh-CN.md) · [← Portfolio](../README.md)

# 02 · EV-Charging Wireless Sensor Network: Topology and Architecture Design

A design study for a distributed EV-charging network. Each charging node watches its own ports, asks its neighbours for help when it is congested, and escalates to a base station when the whole neighbourhood is full. This folder has no code: [project 05](../05-mpi-wsn-simulation/) implements this design.

**Topics:** interconnection topologies, MPI process/thread mapping, non-blocking communication, communication-cost modelling

## 1. Choosing a topology

We compared nine topologies (linear array, ring, star, binary tree, 2-D mesh, 2-D torus, fat tree, hypercube, fully connected) on degree, diameter, link count, scalability and how well they match real charging stations.

**Chosen: 2-D Mesh, as the logical local-neighbour model.**
- Degree is bounded at 2/3/4 (corner/edge/interior), so per-node work does not grow with N.
- The link count is `L = R(C−1) + C(R−1) = O(N)`, and the diameter of a k×k mesh is `2(k−1) = O(√N)`.
- Neighbours in the mesh are geographic neighbours, which is what "ask a nearby station" needs.
- Rejected options: **Torus** wrap-around links join opposite edges of a city, which is not physically realistic. **Star** turns the hub into a bottleneck and a single point of failure. **Hypercube** neighbours are binary-address neighbours, not physical ones. **Fully connected** needs `O(N²)` links.

![Topology comparison](docs/figures/topology-comparison.png)

The mesh is a simplification. A real deployment would need to respect wireless range and irregular station layouts, so some mesh edges would be missing or adjusted.

## 2. Mapping to MPI + threads

| Role | Mapping |
|---|---|
| Base station | MPI rank 0 |
| Charging nodes | MPI ranks 1…N, arranged as a logical 2-D mesh |
| Charging ports | Shared-memory threads inside each node process, updating a shared port-state array |

- **Neighbour query:** a congested node posts `MPI_Irecv` for each neighbour's reply, sends requests with `MPI_Isend`, then waits with `MPI_Waitall`.
- **Escalation:** only when every neighbour is also busy, a congestion alert goes to rank 0, which returns a redirect target.
- **Resources:** N + 1 MPI processes. With C cores per machine and one core per rank, at least `⌈(N+1)/C⌉` machines are needed (9 nodes + 1 base station on 4-core machines = 3 machines). Giving each node T dedicated cores for its port threads raises the need to `1 + N·T` cores.

![Architecture mapping](docs/figures/architecture-mapping.png)
![MPI interaction](docs/figures/mpi-interaction.png)

## 3. Communication cost model

- Transmission time = `payload bytes × 8 / bandwidth`. At 1 Gbps, a 12-byte request takes 0.096 µs and a 20-byte reply takes 0.160 µs.
- Each message is **O(1)**. Each node talks to at most 4 neighbours, so the total traffic per round is **O(N)**. Both statements hold at the same time.
- With B base stations and nodes split evenly, the alert and redirect load per base station falls as `N/B`. Neighbour traffic stays the same, and one message is not transmitted any faster.

![Communication complexity](docs/figures/communication-complexity.png)

The model counts payload serialisation only. Real end-to-end latency adds propagation, MPI/software overhead, queueing and synchronisation. [Project 05](../05-mpi-wsn-simulation/) measures that on a real cluster: about 0.1 ms per message across machines.

## What I learned

- Keep three things apart: the physical network, the logical communication graph, and the cluster hardware.
- Separate "the design could handle this" from "the code actually handles this". A design can allow timeouts and rerouting, but nothing in it is fault-tolerant until those paths are written and tested. Project 05 adds timeouts and an automated checker for exactly this reason.
- `MPI_Waitall` does not time out. If a neighbour never replies, the node hangs. This drove the non-blocking event loop in project 05.

## Files

```
docs/slides.pdf   presentation (12 slides, including topology tables and assumptions)
docs/figures/     slides used above
```
