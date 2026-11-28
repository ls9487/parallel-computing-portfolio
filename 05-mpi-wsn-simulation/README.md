**English** | [中文](README.zh-CN.md) · [← Portfolio](../README.md)

# 05 · EV-Charging Wireless Sensor Network Simulation (MPI + OpenMP)

A working distributed simulator for the network designed in [project 02](../02-wsn-topology-design/). An `m × n` grid of charging nodes runs as MPI processes, each with 6 OpenMP threads for its charging ports. Congested nodes ask their neighbours for free ports, report to a base station when the whole neighbourhood is full, and the base station proposes the nearest free stations. The project also includes an independent checker that recomputes every answer, and latency experiments on up to 32 processes across 4 cluster machines.

**Tech:** C11, Open MPI 4.1, OpenMP, SLURM, Python (analysis and figures), Docker · **Platform:** Monash CAAS cluster + local Docker

## Architecture

![Architecture](docs/figures/architecture.png)

- **World rank 0 = base station.** Ranks 1…m·n are the charging nodes. `MPI_Comm_split` separates them, and the node communicator gets a 2-D Cartesian topology (`MPI_Cart_create`, non-periodic, plus `MPI_Cart_shift` to find neighbours).
- **Inside a node:** `MPI_THREAD_FUNNELED`. Each 1-second cycle opens an OpenMP parallel region with 6 threads, and thread `p` writes only `ports[p]` (no locks needed). After the implicit barrier, the main thread counts free ports. A node is congested when it has fewer than 2 free ports.
- **8 message types:** NB_REQUEST / NB_REPLY / DONE (node ↔ node), REPORT / TICK / ACK (node → base), BASE_REPLY / TERMINATE (base → node). REPORT is sent as a single **MPI derived datatype**.
- **Base station logic:** a report stays valid for 3 seconds (by `MPI_Wtime` on the base). Neighbours with a valid congestion report are skipped. Otherwise the base searches their neighbours, excluding the reporter and nodes known to be congested, and returns every nearest candidate by Manhattan distance, or `NONE_NEARBY`.
- **Clean shutdown:** TERMINATE → stop new requests → DONE to neighbours → drain in-flight messages → ACK with 7 counters → the base reconciles the counts → `MPI_Finalize`.

## Design choices, backed by measurement

We built and compared 2 node versions and 3 base-station versions:

| Version | Approach | Result |
|---|---|---|
| N1 | `MPI_Bsend` + blocking `MPI_Probe` | Lowest neighbour RTT (149–437 µs), but **no timeout**: it cannot handle TERMINATE while waiting |
| **N2 (final)** | `MPI_Isend` send pool + `MPI_Iprobe` event loop + 2 s timeout (silent neighbour → UNKNOWN) | 616–825 µs, robust |
| B1 | Blocking `MPI_Probe` | Lowest report RTT, but **one full core busy** (19.9 s of CPU in 20 s) |
| **B2 (final)** | `MPI_Iprobe` polling with a 200 µs sleep | 0.3–0.7 s of CPU in 20 s, simplest |
| B3 | Pre-posted `MPI_Irecv` + `MPI_Testany` | Similar to B2, with no consistent winner, and more complex |

N2 + B2 is a deliberate trade-off between latency, CPU use, robustness and complexity, not the lowest-latency option. Polling interval sweep: 0 µs (busy-wait) gives the lowest latency at 100% CPU, while 200 µs cuts base CPU about 40× for about 0.5 ms more round-trip time.

![Node versions](docs/figures/node-versions.png)
![Base versions](docs/figures/base-versions.png)

## Correctness: checked by a program, not by eye

- **Scenario mode:** a scripted 3×3, 24-cycle run covers 6 paths (normal, redirect, second ring, none nearby, stale report, timeout) and 59 assertions.
- **Independent checker** ([`src/tools/check_candidates.c`](src/tools/check_candidates.c), plus a Python cross-check) recomputes every candidate list from the logs using the rules.
- **Bug found by the checker:** one CAAS run flagged a mismatch. A timestamp printed with 6 decimals landed exactly on the 3.0 s validity boundary. The fix was printing with `%.17g`, and the re-run passed.
- **Total: 660 executions** (530 measured + 130 warm-ups, local and CAAS). **All 0 mismatches, all ACK counts correct, 0 timeouts.** AddressSanitizer on a separate Linux machine: 0 memory errors.

![Correctness checker](docs/figures/correctness-checker.png)

## Latency on the cluster

60 grid and line configurations (2×2 up to 5×6, and 1×2 up to 1×31) on CAAS, with at most 8 ranks per machine, checked per run with `hostname`:

- **Placement matters more than size.** Neighbour RTT is about 0.6–0.85 ms between ranks on the same machine and about 0.8–1.15 ms across machines. Ping-pong calibration measures a single REPORT at about 0.1 ms across machines and 1–9 µs on the same machine.
- RTT shows **no simple trend with node count**. It mostly follows how many messages cross machines (grid 30–52%, line 7–23%) and the polling interval.
- TERMINATE → all ACKs takes 0.8–1.7 ms.
- Locally (Docker, 12 logical CPUs) a step appears from N ≈ 12 onwards, because N + 1 ranks start to oversubscribe the CPU.

![Placement and RTT](docs/figures/placement-rtt.png)

## Build and run

```bash
cd src
make                                     # builds lab3_N1_B2, lab3_N2_B2 (final), lab3_N2_B1, lab3_N2_B3 and the checker
mpirun --oversubscribe -np 10 ./lab3_N2_B2 -m 3 -n 3 -c 20 -o results -L demo   # 3x3 grid + base = 10 processes
./tools/check_candidates results demo   # recompute every candidate list and compare (exit code 0 = match)
bash scripts/run_correctness.sh          # full scenario suite
```

This exact sequence was rebuilt and run for this repository: 21 reports, 0 mismatches, 9/9 ACKs.

Options: `-c` cycles, `-k` ports, `-t` congestion threshold, `-v` validity window, `-T` timeout, `-P` poll interval (µs), `-M random|scenario`, `-r` seed. Run `./lab3_N2_B2` without arguments to see the full list.

On SLURM, see [`caas_jobs/`](caas_jobs/). `lab3_run_set.job` runs a rotated set of configurations with a fixed seed per repetition.

## Files

```
src/            MPI + OpenMP simulator (main, node N1/N2, base B1/B2/B3), Makefile
src/tools/      candidate checker (C + Python), run analysis, figure scripts
src/scripts/    correctness, validity-window and local Task 3 runners
caas_jobs/      SLURM job scripts and submit helpers
results/        summary CSVs for every run set + a sample base-station log
docs/           slides.pdf (22 slides with appendices), figures/
```

Raw per-run logs (about 17 MB compressed) are not included. The summary CSVs in `results/` hold the numbers above.
