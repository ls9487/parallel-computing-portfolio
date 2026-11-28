**English** | [中文](README.zh-CN.md) · [← Portfolio](../README.md)

# 01 · Prime Search with POSIX Threads and OpenMP

Find every prime below `n` three ways (serial, POSIX threads and OpenMP) and measure how much shared-memory parallelism helps on an 8-core laptop CPU.

**Tech:** C, POSIX threads, OpenMP, `clock_gettime` · **Hardware:** Intel Core i5-12450HX (8 cores / 12 threads)

## Problem

Given `n`, list all primes `< n`, sorted. Print them when `n < 100`; otherwise write them to `Prime.txt`. Report the computation time and the overall time (input, compute and output).

## Design

| Version | File | How it works |
|---|---|---|
| Serial | [`src/prime_serial.c`](src/prime_serial.c) | Trial division up to √k (`i * i <= k`), checking odd candidates only; 2 is added directly. `long long` avoids overflow of `i * i` near 10⁷. |
| POSIX threads | [`src/prime_pthreads.c`](src/prime_pthreads.c) | 30 threads, each with its own contiguous range. The remainder `(n − 3) mod T` is spread one-per-thread over the last threads, so no thread gets a much bigger block. Each thread writes to a **private buffer**. After `pthread_join` the buffers are concatenated and sorted with `qsort`. |
| OpenMP | [`src/prime_openmp.c`](src/prime_openmp.c) | `#pragma omp parallel for schedule(dynamic, 64)` over odd candidates. Dynamic chunks of 64 even out the work, because larger numbers cost more to test. The shared result index is claimed with `#pragma omp atomic capture`, then the result is sorted. |

![POSIX threads design](docs/figures/pthreads-design.png)

## Results (n = 10,000,000)

- Serial: **6.48 s** computation, **7.76 s** overall.
- POSIX threads: speedup rises steeply up to about 8 threads, then flattens. It reaches about **6–7×** from 20 threads, with the best run near 7× at 30 threads. Adding threads beyond the hardware thread count does not keep helping.
- OpenMP and POSIX threads run times track each other closely across both problem size and thread count.

![POSIX speedup vs threads](docs/figures/pthreads-speedup.png)
![POSIX vs OpenMP](docs/figures/pthreads-vs-openmp.png)

## What I would improve (and later did, in project 03)

This was the first project, and reviewing it showed several engineering gaps. All of them were fixed in [project 03](../03-mpi-hybrid-prime-search/):

| Issue here | Fix in project 03 |
|---|---|
| Trial division repeats work for every candidate | Odd-only **segmented sieve** |
| Result array sized `n × 8 bytes` (about 80 MB at n = 10⁷ for about 665k primes) | Growable per-worker buffers |
| OpenMP version updates one shared counter with `atomic capture` for every prime found | Thread-private buffers, no atomics in the hot loop |
| Little input and `malloc` validation | `strtoul` + `errno` + range checks, every allocation checked |
| Work split by count, not by measured cost | Formal block-cyclic vs contiguous study with per-rank timing |

## Build and run

```bash
gcc -O2 -o prime_serial   src/prime_serial.c   -lm
gcc -O2 -pthread -o prime_pthreads src/prime_pthreads.c -lm
gcc -O2 -fopenmp -o prime_openmp   src/prime_openmp.c   -lm

echo 10000000 | ./prime_openmp        # writes Prime.txt (count on line 1, then one prime per line)
```

All three versions output exactly the same primes (checked for n = 50 and n = 100,000).

## Files

```
src/            serial, Pthreads and OpenMP versions
docs/slides.pdf presentation (15 slides)
docs/figures/   slides used above
```

> The output helpers `print_primes` and `save_primes` were rewritten for this repository. The slides show the earlier helper names.
