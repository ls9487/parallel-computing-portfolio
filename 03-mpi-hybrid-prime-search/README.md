**English** | [中文](README.zh-CN.md) · [← Portfolio](../README.md)

# 03 · Distributed Prime Search with MPI and Hybrid MPI + OpenMP

A rebuild of [project 01](../01-pthreads-openmp-prime-search/) for a cluster: an odd-only segmented sieve, distributed across MPI ranks (and OpenMP threads inside each rank), benchmarked with SLURM on Monash's CAAS cluster and compared against a theoretical speedup model.

**Tech:** C11, Open MPI 4.1.5, OpenMP, SLURM · **Platform:** CAAS, AMD EPYC 7763, 16 allocated CPUs per job, GCC 11.2 `-O3`

## Problem

Write every prime `< n` (n up to about 2 billion) to a text file in ascending order. The output must match a serial reference exactly. All timings are **end-to-end wall-clock**, including collection and file output, not just the search.

## Design

![MPI pipeline](docs/figures/mpi-pipeline.png)

**Algorithm: odd-only segmented sieve.** Index `i` stands for the odd number `2i + 3`, and 2 is handled separately. Base primes up to √n are found once and broadcast. Composites are marked one segment at a time, which keeps memory bounded and stays cache-friendly. After the base primes are known, segments are independent, so the sieve parallelises well.

**Segment size: 65,536 odd candidates.** This came from a sweep of 32K–512K over 30 problem sizes (650M–2.1B), with 5 measured runs each. 64K was fastest on 17 of the 30 sizes. It is the best value for this CPU and input range, not a universal optimum.

**Task 1: MPI with block-cyclic distribution** ([`src/prime_mpi.c`](src/prime_mpi.c))
- Segment `b` is owned by rank `b mod P`, so expensive and cheap segments are interleaved across ranks.
- Each rank sieves into a private, growable buffer. The root collects counts and data with `MPI_Gather` / `MPI_Gatherv` and **rebuilds the global segment order from the segment metadata**, so no global sort is needed.
- A buffered decimal writer replaces `fprintf`. In a pilot this cut overall time by about 46–50% at n = 300M–500M, so every version uses the same writer to keep comparisons fair.
- Input is validated (`strtoul` + `errno` + trailing characters + `n ≥ 2`). Every allocation is checked. `Gatherv` `int` counts are range-checked.

**Task 2: hybrid MPI + OpenMP** ([`src/prime_mpi_openmp.c`](src/prime_mpi_openmp.c))
- `MPI_Init_thread(MPI_THREAD_FUNNELED)`: only the main thread makes MPI calls.
- Inside each rank, OpenMP threads take **contiguous groups** of that rank's segments, each with a private marker array and result buffer. Concatenating the thread buffers keeps segment order, so Task 1's reconstruction is reused unchanged. The hot loop has no atomics.

![Hybrid design](docs/figures/hybrid-design.png)

## Results

All runs on CAAS use 1 warm-up plus 5–8 measured repeats, with the run order rotated to spread out cluster noise.

**Block-cyclic vs contiguous distribution** (30 problem sizes):

| Metric | Contiguous | Block-cyclic |
|---|---:|---:|
| Mean overall time | 2.345 s | **2.197 s** (−6.3%) |
| Cross-rank compute-time CV | 7.34% | **0.72%** |
| Max/mean compute imbalance | 1.078 | **1.011** |
| Faster on | 2 / 30 sizes | **28 / 30 sizes** |

**MPI vs OpenMP, 16 workers, 30 problem sizes (600M–1.18B):** serial 3.422 s → OpenMP 2.098 s (**1.63×**) → MPI 1.981 s (**1.73×**).

**Strong scaling at n = 1B:**

| Workers | 1 | 2 | 4 | 8 | 16 | 32 (oversubscribed) |
|---|---:|---:|---:|---:|---:|---:|
| MPI speedup | 1.09× | 1.35× | 1.61× | 1.74× | **1.82×** | 0.99× |
| OpenMP speedup | 1.06× | 1.35× | 1.57× | 1.69× | **1.79×** | 1.73× |

![Speedup vs workers](docs/figures/speedup-vs-workers.png)

Why speedup stops near 1.8×: the search itself scales well, but writing about 50 million primes to one text file is serial work on the root. At 32 MPI ranks on 16 CPUs, the **collection time jumps from about 0.09 s to about 1.7 s**, and the run-to-run spread grows a lot (CV 38%).

**Hybrid (4 MPI ranks × T threads):** speedup rises from 1.58× (4×1) to **1.81× (4×4)**, then dips slightly at 4×8. At matched total workers, plain OpenMP beat hybrid at all four points. A single-run pilot had suggested the opposite; the formal repeated runs did not support it, so we reported the formal result.

**Theory vs measurement:** model `T = T_fixed + T_search / workers + T_collection(measured)`. It tracks the measured MPI speedup within about 0.04×, including the drop at 32 ranks. Because it uses the measured collection term, it explains the curve rather than predicting it.

![Empirical vs theoretical speedup](docs/figures/empirical-vs-theory.png)

Correctness: prime counts and byte-for-byte output match the serial reference. It also runs across two nodes: 32 ranks on 2 × 16 CPUs, and 8 ranks × 4 threads.

## Problems I hit and fixed

- **Concurrent jobs shared output files.** Six formal jobs were submitted without dependencies and wrote to the same file names, which can cause I/O contention and overwrites. That batch was thrown out and re-run in sequence with `--dependency=afterok`, each job in its own output directory.
- **Errors were hidden.** Warm-up runs sent stdout to `/dev/null`, and some errors were printed to stdout, so only `MPI_Abort` showed up. Errors now go to `stderr`.
- **Pilot vs formal.** One noisy run is a feasibility check, not a result.
- **"16 cores" wording.** SLURM proves 16 *allocated CPU slots*. Calling them physical cores needs topology and binding evidence.

## Build and run

```bash
mpicc -O3 -std=c11 -Wall -Wextra -o prime_mpi        src/prime_mpi.c -lm
mpicc -O3 -std=c11 -Wall -Wextra -fopenmp -o prime_hybrid src/prime_mpi_openmp.c -lm

mpirun -np 16 ./prime_mpi 1000000000                       # writes MPI_Primes.txt
OMP_NUM_THREADS=4 mpirun -np 4 ./prime_hybrid 1000000000  # writes Hybrid_Primes.txt
```

Both programs were rebuilt and run for this repository (Open MPI, n = 10⁷). Their output matches an independent sieve: 664,579 primes.

On a SLURM cluster, see [`caas_jobs/`](caas_jobs/). Those scripts compile the sources under their original names (`task1`, `task2`) and also use serial and OpenMP baseline programs that are not included here.

## Files

```
src/          prime_mpi.c (Task 1), prime_mpi_openmp.c (Task 2)
caas_jobs/    SLURM scripts: pilots, formal experiments, correctness, multi-node
results/      raw CAAS output: per-run CSVs, per-rank timings, logs (job IDs in file names)
docs/         slides.pdf (17 slides with appendices), figures/
```
