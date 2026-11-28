[English](README.md) | **中文** · [← 作品集](../README.zh-CN.md)

# 05 · 电动车充电无线传感器网络模拟（MPI + OpenMP）

这是[项目 02](../02-wsn-topology-design/README.zh-CN.md) 设计的网络的可运行分布式模拟器。`m × n` 个充电节点组成网格，每个节点是一个 MPI 进程，用 6 个 OpenMP 线程代表 6 个充电口。拥堵的节点会先向邻居询问空闲充电口；整片邻居都满时上报 base station，由 base station 给出最近的空闲站点。项目还包括一个独立的检查器，会重新计算每一个答案；延迟实验最多跑到 32 个进程，分布在 4 台集群机器上。

**技术：** C11、Open MPI 4.1、OpenMP、SLURM、Python（分析与作图）、Docker · **平台：** Monash CAAS 集群 + 本地 Docker

## 架构

![架构](docs/figures/architecture.png)

- **World rank 0 = base station**，rank 1…m·n 是充电节点。用 `MPI_Comm_split` 把两者分开，节点的 communicator 上建立 2-D Cartesian 拓扑（`MPI_Cart_create`，不循环；再用 `MPI_Cart_shift` 找邻居）。
- **节点内部：** 使用 `MPI_THREAD_FUNNELED`。每个 1 秒的周期开一个 6 线程的 OpenMP 并行区，线程 `p` 只写 `ports[p]`，所以不需要锁。隐式 barrier 之后，由主线程统计空闲充电口；空闲口少于 2 个就算拥堵。
- **8 种消息：** NB_REQUEST / NB_REPLY / DONE（节点 ↔ 节点）、REPORT / TICK / ACK（节点 → base）、BASE_REPLY / TERMINATE（base → 节点）。REPORT 用一个 **MPI derived datatype** 一次发送。
- **Base station 逻辑：** 每份报告有效 3 秒（按 base 自己的 `MPI_Wtime` 计）。有有效拥堵报告的邻居会被跳过；否则在它们的邻居里找，排除报告者和已知拥堵的节点，按曼哈顿距离返回所有最近的候选，找不到就返回 `NONE_NEARBY`。
- **正常结束：** TERMINATE → 停止发新请求 → 向邻居发 DONE → 处理完还在路上的消息 → 回 ACK（带 7 个计数）→ base 核对计数 → `MPI_Finalize`。

## 用测量来支撑的设计选择

我们实现并比较了 2 个节点版本和 3 个 base station 版本：

| 版本 | 做法 | 结果 |
|---|---|---|
| N1 | `MPI_Bsend` + 阻塞 `MPI_Probe` | 邻居 RTT 最低（149–437 µs），但**没有超时**，等待时无法处理 TERMINATE |
| **N2（最终）** | `MPI_Isend` 发送池 + `MPI_Iprobe` 事件循环 + 2 秒超时（不回应的邻居记为 UNKNOWN） | 616–825 µs，稳健 |
| B1 | 阻塞 `MPI_Probe` | 报告 RTT 最低，但**一整个核一直被占满**（20 秒里用了 19.9 秒 CPU） |
| **B2（最终）** | `MPI_Iprobe` 轮询，每次 sleep 200 µs | 20 秒里只用 0.3–0.7 秒 CPU，实现最简单 |
| B3 | 预先挂好 `MPI_Irecv` + `MPI_Testany` | 和 B2 差不多，没有稳定的胜负，但更复杂 |

选 N2 + B2 是在延迟、CPU 占用、稳健性和复杂度之间做的取舍，不是延迟最低的组合。轮询间隔的扫描结果：0 µs（忙等）延迟最低，但 CPU 占用 100%；200 µs 让 base 的 CPU 占用降低约 40 倍，代价是往返时间多约 0.5 ms。

![节点版本](docs/figures/node-versions.png)
![Base 版本](docs/figures/base-versions.png)

## 正确性：靠程序检查，不靠肉眼

- **Scenario 模式：** 一个预先写好的 3×3、24 周期的场景，覆盖 6 条路径（正常、转向、第二圈、附近都没有、过期报告、超时），共 59 条断言。
- **独立检查器**（[`src/tools/check_candidates.c`](src/tools/check_candidates.c)，另有 Python 版本交叉检查）按规则从 log 重新算出每一份候选列表。
- **检查器抓到的 bug：** CAAS 上有一次运行报了 mismatch。原因是时间戳只打印 6 位小数，刚好落在 3.0 秒的有效期边界上。改成用 `%.17g` 打印后重跑，通过。
- **总共 660 次执行**（530 次正式 + 130 次 warm-up，本地加 CAAS）：**全部 0 mismatch，ACK 计数全部正确，0 次超时。** 在另一台 Linux 机器上跑 AddressSanitizer：0 个内存错误。

![正确性检查器](docs/figures/correctness-checker.png)

## 集群上的延迟

在 CAAS 上跑了 60 种网格和单行配置（2×2 到 5×6，1×2 到 1×31），每台机器最多 8 个 rank，每次运行都用 `hostname` 核对放置：

- **进程放在哪里比规模更重要。** 同一台机器上的 rank 之间，邻居 RTT 约 0.6–0.85 ms；跨机器约 0.8–1.15 ms。Ping-pong 校准测得：单条 REPORT 跨机器约 0.1 ms，同机器 1–9 µs。
- RTT **和节点数没有简单的趋势**，主要取决于有多少消息要跨机器（网格 30–52%，单行 7–23%）以及轮询间隔。
- 从 TERMINATE 到收齐所有 ACK 需要 0.8–1.7 ms。
- 本地 Docker（12 个逻辑 CPU）上，N ≈ 12 之后延迟出现台阶，因为 N + 1 个 rank 开始超订 CPU。

![放置与 RTT](docs/figures/placement-rtt.png)

## 编译与运行

```bash
cd src
make                                     # 编译 lab3_N1_B2、lab3_N2_B2（最终版）、lab3_N2_B1、lab3_N2_B3 和检查器
mpirun --oversubscribe -np 10 ./lab3_N2_B2 -m 3 -n 3 -c 20 -o results -L demo   # 3x3 网格 + base = 10 个进程
./tools/check_candidates results demo   # 重新计算每份候选列表并比对（exit code 0 = 一致）
bash scripts/run_correctness.sh          # 完整的 scenario 测试
```

上面这组命令为这个 repo 重新编译并跑过一遍：21 份报告，0 mismatch，9/9 ACK。

参数：`-c` 周期数、`-k` 充电口数、`-t` 拥堵阈值、`-v` 有效期、`-T` 超时、`-P` 轮询间隔（µs）、`-M random|scenario`、`-r` 随机种子。不带参数运行 `./lab3_N2_B2` 可以看到完整列表。

在 SLURM 上运行，请看 [`caas_jobs/`](caas_jobs/)。`lab3_run_set.job` 会轮换执行一组配置，每次重复用固定的种子。

## 文件

```
src/            MPI + OpenMP 模拟器（main、节点 N1/N2、base B1/B2/B3）、Makefile
src/tools/      候选检查器（C + Python）、运行分析、作图脚本
src/scripts/    正确性、有效期、本地 Task 3 的运行脚本
caas_jobs/      SLURM 作业脚本和提交辅助脚本
results/        每组运行的汇总 CSV + 一份 base station log 样本
docs/           slides.pdf（22 页，含附录）、figures/
```

每次运行的原始 log（压缩后约 17 MB）没有放进来；`results/` 里的汇总 CSV 已经包含上面所有数字。
