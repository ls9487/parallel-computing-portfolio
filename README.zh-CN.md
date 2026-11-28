[English](README.md) | **中文**

# 并行计算作品集

五个用 C 和 CUDA 写的并行与分布式计算项目，内容包括：共享内存多线程、分布式内存 MPI、MPI + OpenMP 混合并行、GPU kernel，以及一个在 SLURM 集群上运行的多进程传感器网络模拟。

这些是 Monash University **FIT3143 Parallel Computing**（2026 年第二学期）的课程作业，由两人小组完成，组员为 [Lingsha Deng](https://github.com/lden0031)。

每个项目都按同一套方法做：先写一个正确的 baseline；每次只改一个变量；用多次重复测量；最后如实写出数据能说明什么、不能说明什么。

## 项目

| # | 项目 | 主要技术 | 平台 |
|---|---|---|---|
| 01 | [Pthreads 与 OpenMP 质数搜索](01-pthreads-openmp-prime-search/README.zh-CN.md) | POSIX threads、OpenMP `parallel for`、dynamic scheduling、atomic | Intel i5-12450HX 笔记本 |
| 02 | [无线传感器网络：拓扑与架构设计](02-wsn-topology-design/README.zh-CN.md) | 拓扑分析、MPI 进程/线程映射、通信开销模型 | 纯设计（无代码） |
| 03 | [MPI 与 MPI + OpenMP 混合分布式质数搜索](03-mpi-hybrid-prime-search/README.zh-CN.md) | Segmented sieve、block-cyclic 分配、`MPI_Gatherv`、Amdahl 模型、SLURM | Monash CAAS 集群（AMD EPYC 7763） |
| 04 | [CUDA GPU 图像旋转](04-cuda-image-rotation/README.zh-CN.md) | CUDA kernel、2D grid/block 映射、pinned memory、streams、Nsight Systems、cuFile | RTX 4050 Laptop GPU |
| 05 | [MPI + OpenMP 电动车充电传感器网络模拟](05-mpi-wsn-simulation/README.zh-CN.md) | `MPI_Cart_create`、非阻塞事件循环、derived datatype、OpenMP 线程、自动正确性检查器 | CAAS 集群 + Docker |

项目 02 是设计，项目 05 是它的实现。

## 技能对照

| 技能 | 01 | 02 | 03 | 04 | 05 |
|---|:-:|:-:|:-:|:-:|:-:|
| POSIX threads（`pthread_create/join`） | ✓ | | | | |
| OpenMP（work-sharing、scheduling、私有 buffer） | ✓ | ✓ | ✓ | | ✓ |
| MPI 点对点通信（阻塞 + 非阻塞） | | ✓ | | | ✓ |
| MPI 集合通信（`Bcast`、`Gather`、`Gatherv`） | | | ✓ | | |
| MPI 虚拟拓扑与 communicator | | ✓ | | | ✓ |
| MPI + OpenMP 混合（`MPI_THREAD_FUNNELED`） | | ✓ | ✓ | | ✓ |
| CUDA kernel、host↔device 传输、streams | | | | ✓ | |
| GPU profiling（Nsight Systems） | | | | ✓ | |
| 在共享集群上用 SLURM 跑批处理作业 | | | ✓ | | ✓ |
| 负载均衡与工作分配 | ✓ | | ✓ | | |
| 性能建模（Amdahl、通信开销） | | ✓ | ✓ | ✓ | ✓ |
| Benchmark 设计（warm-up、重复、平衡顺序、原始 CSV） | | | ✓ | ✓ | ✓ |
| 自动化正确性检查 | | | ✓ | ✓ | ✓ |

## 文件结构

各项目文件夹在适用的地方都用同一套结构：

```
NN-project-name/
├─ README.md            做了什么、怎么做、结果、怎么运行
├─ src/                 源代码
├─ caas_jobs/ scripts/  SLURM 作业脚本与运行脚本
├─ results/ evidence/   数字背后的原始测量（CSV、log）
└─ docs/
   ├─ slides.pdf        我们当时的 presentation
   └─ figures/          README 里用到的 slides
```

## 致谢

由 **Li Shen Yang** 与 **[Lingsha Deng](https://github.com/lden0031)** 两人合作完成，设计、代码、实验和 slides 都是两人一起做的。

原始作业题目与评分标准属于 Monash University，不在本 repo 中。

仅作作品展示用途，不授权他人重复使用代码。
