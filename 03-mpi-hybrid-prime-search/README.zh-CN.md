[English](README.md) | **中文** · [← 作品集](../README.zh-CN.md)

# 03 · MPI 与 MPI + OpenMP 混合分布式质数搜索

把[项目 01](../01-pthreads-openmp-prime-search/README.zh-CN.md) 改写成能在集群上跑的版本：用只存奇数的 segmented sieve，分配到多个 MPI rank（每个 rank 内再用 OpenMP 线程），在 Monash CAAS 集群上通过 SLURM 做 benchmark，并和理论加速模型比较。

**技术：** C11、Open MPI 4.1.5、OpenMP、SLURM · **平台：** CAAS，AMD EPYC 7763，每个作业分配 16 个 CPU，GCC 11.2 `-O3`

## 问题

把所有小于 `n`（n 最大约 20 亿）的质数按升序写入文本文件，输出必须和 serial 参考版本完全一致。所有计时都是**端到端 wall-clock**，包括收集结果和写文件，不只是搜索部分。

## 设计

![MPI 流程](docs/figures/mpi-pipeline.png)

**算法：只存奇数的 segmented sieve。** 下标 `i` 代表奇数 `2i + 3`，2 单独处理。√n 以内的 base primes 只算一次，然后广播出去；合数按段标记，内存有上限，也对 cache 友好。拿到 base primes 之后，各段互不依赖，所以 sieve 很适合并行。

**段大小：65,536 个奇数候选。** 这是在 30 个问题规模（6.5 亿–21 亿）上扫描 32K–512K、每个测 5 次后选出来的：64K 在 30 个规模里有 17 个最快。它只是这颗 CPU 和这个输入范围下的最佳值，不是普遍的最优值。

**Task 1：MPI + block-cyclic 分配**（[`src/prime_mpi.c`](src/prime_mpi.c)）
- 第 `b` 段归 rank `b mod P`，这样贵的段和便宜的段会交错分给不同的 rank。
- 每个 rank 把结果写进自己可增长的私有 buffer。root 用 `MPI_Gather` / `MPI_Gatherv` 收集数量和数据，再**根据每段的元数据重建全局顺序**，不需要全局排序。
- 用带缓冲的十进制写入器取代 `fprintf`。试跑时，在 n = 3 亿–5 亿下总时间减少约 46–50%。为了比较公平，所有版本都用同一个写入器。
- 输入检查（`strtoul` + `errno` + 尾部字符 + `n ≥ 2`），每次内存分配都检查，`Gatherv` 的 `int` 计数做范围检查。

**Task 2：MPI + OpenMP 混合**（[`src/prime_mpi_openmp.c`](src/prime_mpi_openmp.c)）
- `MPI_Init_thread(MPI_THREAD_FUNNELED)`：只有主线程调用 MPI。
- 每个 rank 内，OpenMP 线程各自拿该 rank 负责的**一组连续的段**，每个线程有自己的标记数组和结果 buffer。按线程顺序拼接就能保持段的顺序，所以 Task 1 的重建逻辑可以原样复用。热循环里没有 atomic。

![混合设计](docs/figures/hybrid-design.png)

## 结果

CAAS 上所有实验都是 1 次 warm-up 加 5–8 次正式测量，并轮换执行顺序，把集群噪声分散开。

**Block-cyclic vs contiguous 分配**（30 个问题规模）：

| 指标 | Contiguous | Block-cyclic |
|---|---:|---:|
| 平均总时间 | 2.345 s | **2.197 s**（−6.3%） |
| 各 rank 计算时间的 CV | 7.34% | **0.72%** |
| 最大/平均计算时间比 | 1.078 | **1.011** |
| 更快的规模数 | 2 / 30 | **28 / 30** |

**MPI vs OpenMP，16 个 worker，30 个规模（6 亿–11.8 亿）：** serial 3.422 s → OpenMP 2.098 s（**1.63×**）→ MPI 1.981 s（**1.73×**）。

**Strong scaling（n = 10 亿）：**

| Worker 数 | 1 | 2 | 4 | 8 | 16 | 32（超订） |
|---|---:|---:|---:|---:|---:|---:|
| MPI 加速比 | 1.09× | 1.35× | 1.61× | 1.74× | **1.82×** | 0.99× |
| OpenMP 加速比 | 1.06× | 1.35× | 1.57× | 1.69× | **1.79×** | 1.73× |

![加速比与 worker 数](docs/figures/speedup-vs-workers.png)

为什么加速比停在 1.8× 左右：搜索本身扩展得很好，但把约 5,000 万个质数写进一个文本文件，是 root 上的串行工作。在 16 个 CPU 上跑 32 个 MPI rank 时，**收集时间从约 0.09 s 跳到约 1.7 s**，每次运行的结果差异也变得很大（CV 38%）。

**混合（4 个 MPI rank × T 个线程）：** 加速比从 1.58×（4×1）升到 **1.81×（4×4）**，到 4×8 略有下降。在 worker 总数相同的情况下，四个点上都是纯 OpenMP 比混合版本快。单次试跑曾显示相反的结果，但正式的多次重复测量不支持，所以我们报告的是正式结果。

**理论 vs 实测：** 模型为 `T = T_fixed + T_search / workers + T_collection(实测)`。它和实测的 MPI 加速比相差都在约 0.04× 以内，包括 32 个 rank 时的下降。不过它用的是实测的收集时间，所以是用来解释曲线的，不是事先预测。

![实测 vs 理论加速比](docs/figures/empirical-vs-theory.png)

正确性：质数个数和输出文件都和 serial 参考版本逐字节一致。程序也能跨两个节点运行：32 个 rank 跑在 2 × 16 个 CPU 上，以及 8 个 rank × 4 个线程。

## 遇到并解决的问题

- **并发作业共用输出文件。** 曾经一次提交 6 个正式作业，没设依赖，它们写同名文件，可能造成 I/O 争用和互相覆盖。那一批全部作废，改用 `--dependency=afterok` 串行重跑，每个作业有独立的输出目录。
- **错误信息被藏起来了。** warm-up 把 stdout 丢到 `/dev/null`，而有些错误打印在 stdout 上，所以只看得到 `MPI_Abort`。现在错误一律写到 `stderr`。
- **试跑 vs 正式。** 一次有噪声的运行只能证明可行，不能当结论。
- **"16 核"的说法。** SLURM 只能证明分配了 16 个 *CPU slot*，要说是物理核，还需要拓扑和绑定的证据。

## 编译与运行

```bash
mpicc -O3 -std=c11 -Wall -Wextra -o prime_mpi        src/prime_mpi.c -lm
mpicc -O3 -std=c11 -Wall -Wextra -fopenmp -o prime_hybrid src/prime_mpi_openmp.c -lm

mpirun -np 16 ./prime_mpi 1000000000                       # 写入 MPI_Primes.txt
OMP_NUM_THREADS=4 mpirun -np 4 ./prime_hybrid 1000000000  # 写入 Hybrid_Primes.txt
```

两个程序都为这个 repo 重新编译并运行过（Open MPI，n = 10⁷），输出和一个独立实现的 sieve 一致：664,579 个质数。

在 SLURM 集群上运行，请看 [`caas_jobs/`](caas_jobs/)。这些脚本用原来的文件名（`task1`、`task2`）编译源码，还会用到 serial 和 OpenMP 的 baseline 程序，这两个程序不在本 repo 里。

## 文件

```
src/          prime_mpi.c（Task 1）、prime_mpi_openmp.c（Task 2）
caas_jobs/    SLURM 脚本：试跑、正式实验、正确性、多节点
results/      CAAS 原始输出：每次运行的 CSV、每个 rank 的计时、log（文件名里有 job ID）
docs/         slides.pdf（17 页，含附录）、figures/
```
