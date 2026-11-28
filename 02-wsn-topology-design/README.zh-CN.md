[English](README.md) | **中文** · [← 作品集](../README.zh-CN.md)

# 02 · 电动车充电无线传感器网络：拓扑与架构设计

这是一个分布式电动车充电网络的设计研究。每个充电节点监控自己的充电口；拥堵时先向邻居求助；如果整片邻居都满了，再上报 base station。本文件夹没有代码，这个设计在[项目 05](../05-mpi-wsn-simulation/README.zh-CN.md) 里实现。

**主题：** 互连拓扑、MPI 进程/线程映射、非阻塞通信、通信开销建模

## 1. 选择拓扑

我们比较了九种拓扑：linear array、ring、star、binary tree、2-D mesh、2-D torus、fat tree、hypercube、fully connected。比较的指标是 degree、diameter、链路数、可扩展性，以及和真实充电站分布是否吻合。

**选择：2-D Mesh，作为逻辑上的"本地邻居"通信模型。**
- Degree 有上限（角 2 / 边 3 / 内部 4），每个节点的工作量不会随 N 增长。
- 链路数 `L = R(C−1) + C(R−1) = O(N)`；k×k mesh 的 diameter 是 `2(k−1) = O(√N)`。
- Mesh 上的邻居就是地理上的邻居，正好符合"问附近的站"这个需求。
- 没选的原因：**Torus** 的 wrap-around 链路把城市两端连在一起，物理上不现实；**Star** 的中心会成为瓶颈和单点故障；**Hypercube** 的邻居是二进制地址上的邻居，不是物理上的邻居；**Fully connected** 需要 `O(N²)` 条链路。

![拓扑比较](docs/figures/topology-comparison.png)

Mesh 是一种简化。实际部署还要考虑无线通信距离和站点分布不规则的问题，所以部分 mesh 边会缺失或需要调整。

## 2. 映射到 MPI + 线程

| 角色 | 映射 |
|---|---|
| Base station | MPI rank 0 |
| 充电节点 | MPI rank 1…N，按逻辑 2-D mesh 排列 |
| 充电口 | 每个节点进程里的共享内存线程，更新共享的充电口状态数组 |

- **询问邻居：** 拥堵节点先为每个邻居的回复挂好 `MPI_Irecv`，用 `MPI_Isend` 发请求，再用 `MPI_Waitall` 等待。
- **上报：** 只有所有邻居也都忙的时候，才向 rank 0 发拥堵警报，rank 0 回复一个可以转去的站点。
- **资源：** 一共 N + 1 个 MPI 进程。每台机器 C 核、每个 rank 用一核时，至少需要 `⌈(N+1)/C⌉` 台机器（9 个节点 + 1 个 base station，用 4 核机器，需要 3 台）。如果每个节点要给充电口线程 T 个独占核，总需求就变成 `1 + N·T` 核。

![架构映射](docs/figures/architecture-mapping.png)
![MPI 交互](docs/figures/mpi-interaction.png)

## 3. 通信开销模型

- 传输时间 = `payload bytes × 8 / bandwidth`。在 1 Gbps 下，12 字节的请求需要 0.096 µs，20 字节的回复需要 0.160 µs。
- 单条消息是 **O(1)**；每个节点最多和 4 个邻居通信，所以每轮的总流量是 **O(N)**。两者同时成立。
- 有 B 个 base station、节点平均分配时，每个 base station 处理的警报和转向负载按 `N/B` 下降。邻居之间的流量不变，单条消息的传输也不会变快。

![通信复杂度](docs/figures/communication-complexity.png)

这个模型只算了 payload 的序列化时间。真实的端到端延迟还包括传播、MPI/软件开销、排队和同步。[项目 05](../05-mpi-wsn-simulation/README.zh-CN.md) 在真实集群上量过：跨机器每条消息大约 0.1 ms。

## 学到的东西

- 要分清三件事：物理网络、逻辑通信图、集群硬件。
- 要分清"设计上可以处理"和"代码真的处理了"。设计里可以允许超时和改道，但在这些路径真正写出来并测试之前，什么都不算容错。项目 05 加了超时和自动检查器，就是为了这一点。
- `MPI_Waitall` 不会超时。只要有一个邻居一直不回复，节点就会卡住。这正是项目 05 改用非阻塞事件循环的原因。

## 文件

```
docs/slides.pdf   presentation（12 页，包括拓扑表和假设）
docs/figures/     上面用到的 slides
```
