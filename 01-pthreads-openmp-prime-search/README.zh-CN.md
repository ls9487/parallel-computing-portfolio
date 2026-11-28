[English](README.md) | **中文** · [← 作品集](../README.zh-CN.md)

# 01 · POSIX Threads 与 OpenMP 质数搜索

用三种方式（serial、POSIX threads、OpenMP）找出所有小于 `n` 的质数，测量共享内存并行在一颗 8 核笔记本 CPU 上能带来多少加速。

**技术：** C、POSIX threads、OpenMP、`clock_gettime` · **硬件：** Intel Core i5-12450HX（8 核 / 12 线程）

## 问题

给定 `n`，按升序列出所有小于 `n` 的质数。`n < 100` 时直接打印，否则写入 `Prime.txt`。分别记录计算时间和总时间（包括输入、计算和输出）。

## 设计

| 版本 | 文件 | 做法 |
|---|---|---|
| Serial | [`src/prime_serial.c`](src/prime_serial.c) | 试除到 √k（`i * i <= k`），只检查奇数候选，2 直接加入。用 `long long`，避免 10⁷ 附近 `i * i` 溢出。 |
| POSIX threads | [`src/prime_pthreads.c`](src/prime_pthreads.c) | 30 个线程，每个负责一段连续范围。余数 `(n − 3) mod T` 分给最后几个线程，每个多一个，这样不会有某个线程分到特别大的一块。每个线程写自己的**私有 buffer**，`pthread_join` 后合并，再用 `qsort` 排序。 |
| OpenMP | [`src/prime_openmp.c`](src/prime_openmp.c) | 对奇数候选用 `#pragma omp parallel for schedule(dynamic, 64)`。数字越大，试除越贵，所以用 64 一块的动态分配来平衡工作量。共享的结果下标用 `#pragma omp atomic capture` 领取，最后排序。 |

![POSIX threads 设计](docs/figures/pthreads-design.png)

## 结果（n = 10,000,000）

- Serial：计算 **6.48 s**，总时间 **7.76 s**。
- POSIX threads：到 8 个线程左右，加速比上升很快，之后趋于平缓。从 20 个线程开始稳定在 **6–7×** 左右，30 个线程时最好，接近 7×。线程数超过硬件线程数后，再加线程就没有持续收益了。
- OpenMP 和 POSIX threads 的运行时间，无论是随问题规模还是随线程数变化，都非常接近。

![POSIX 加速比与线程数](docs/figures/pthreads-speedup.png)
![POSIX vs OpenMP](docs/figures/pthreads-vs-openmp.png)

## 可以改进的地方（后来在项目 03 里改了）

这是第一个项目，回头检查时发现了几个工程上的不足，后来都在[项目 03](../03-mpi-hybrid-prime-search/README.zh-CN.md) 里修好了：

| 这里的问题 | 项目 03 的做法 |
|---|---|
| 试除法对每个候选数都重复做工作 | 只存奇数的 **segmented sieve** |
| 结果数组按 `n × 8 bytes` 分配（n = 10⁷ 时约 80 MB，但质数只有约 66.5 万个） | 每个 worker 一个可增长的 buffer |
| OpenMP 版本每找到一个质数，都要对同一个共享计数器做 `atomic capture` | 线程私有 buffer，热循环里没有 atomic |
| 输入和 `malloc` 检查不足 | `strtoul` + `errno` + 范围检查，每次分配都检查 |
| 按数量平分工作，而不是按实测成本 | 正式比较 block-cyclic 与 contiguous，并记录每个 rank 的计时 |

## 编译与运行

```bash
gcc -O2 -o prime_serial   src/prime_serial.c   -lm
gcc -O2 -pthread -o prime_pthreads src/prime_pthreads.c -lm
gcc -O2 -fopenmp -o prime_openmp   src/prime_openmp.c   -lm

echo 10000000 | ./prime_openmp        # 写入 Prime.txt（第一行是数量，之后每行一个质数）
```

三个版本的输出完全相同（用 n = 50 和 n = 100,000 核对过）。

## 文件

```
src/            serial、Pthreads、OpenMP 三个版本
docs/slides.pdf presentation（15 页）
docs/figures/   上面用到的 slides
```

> 输出函数 `print_primes` 和 `save_primes` 是为这个 repo 重写的，slides 里显示的还是之前的函数名。
