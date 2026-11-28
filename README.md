**English** | [中文](README.zh-CN.md)

# Parallel Computing Portfolio

Five parallel and distributed computing projects in C and CUDA: shared-memory threading, distributed-memory MPI, hybrid MPI + OpenMP, GPU kernels, and a multi-process sensor-network simulation, run on a SLURM cluster.

Coursework from Monash University **FIT3143 Parallel Computing** (Semester 2, 2026), done as a two-person team with [Lingsha Deng](https://github.com/lden0031).

Every project follows the same pattern: build a correct baseline, change one thing at a time, measure it with repeated runs, and report what the numbers do and do not show.

## Projects

| # | Project | Main techniques | Platform |
|---|---|---|---|
| 01 | [Prime search with Pthreads and OpenMP](01-pthreads-openmp-prime-search/) | POSIX threads, OpenMP `parallel for`, dynamic scheduling, atomics | Intel i5-12450HX laptop |
| 02 | [Wireless sensor network: topology and architecture design](02-wsn-topology-design/) | Topology analysis, MPI process/thread mapping, communication cost model | Design study (no code) |
| 03 | [Distributed prime search with MPI and hybrid MPI + OpenMP](03-mpi-hybrid-prime-search/) | Segmented sieve, block-cyclic distribution, `MPI_Gatherv`, Amdahl-style model, SLURM | Monash CAAS cluster (AMD EPYC 7763) |
| 04 | [GPU image rotation with CUDA](04-cuda-image-rotation/) | CUDA kernels, 2D grid/block mapping, pinned memory, streams, Nsight Systems, cuFile | RTX 4050 Laptop GPU |
| 05 | [EV-charging sensor network simulation with MPI + OpenMP](05-mpi-wsn-simulation/) | `MPI_Cart_create`, non-blocking event loop, derived datatypes, OpenMP threads, automated correctness checker | CAAS cluster + Docker |

Project 02 is the design and project 05 is its implementation.

## Skills by project

| Skill | 01 | 02 | 03 | 04 | 05 |
|---|:-:|:-:|:-:|:-:|:-:|
| POSIX threads (`pthread_create/join`) | ✓ | | | | |
| OpenMP (work-sharing, scheduling, private buffers) | ✓ | ✓ | ✓ | | ✓ |
| MPI point-to-point (blocking + non-blocking) | | ✓ | | | ✓ |
| MPI collectives (`Bcast`, `Gather`, `Gatherv`) | | | ✓ | | |
| MPI virtual topologies and communicators | | ✓ | | | ✓ |
| Hybrid MPI + OpenMP (`MPI_THREAD_FUNNELED`) | | ✓ | ✓ | | ✓ |
| CUDA kernels, host↔device transfers, streams | | | | ✓ | |
| GPU profiling (Nsight Systems) | | | | ✓ | |
| SLURM batch jobs on a shared cluster | | | ✓ | | ✓ |
| Load balancing and workload distribution | ✓ | | ✓ | | |
| Performance modelling (Amdahl, communication cost) | | ✓ | ✓ | ✓ | ✓ |
| Benchmark design (warm-ups, repeats, counterbalanced order, raw CSVs) | | | ✓ | ✓ | ✓ |
| Automated correctness checking | | | ✓ | ✓ | ✓ |

## Repository layout

Each project folder has the same structure where it applies:

```
NN-project-name/
├─ README.md            what was built, how, results, how to run
├─ src/                 source code
├─ caas_jobs/ scripts/  SLURM job scripts and run scripts
├─ results/ evidence/   raw measurements (CSV, logs) behind the numbers
└─ docs/
   ├─ slides.pdf        the presentation we gave
   └─ figures/          slides used in the README
```

## Credits

Team project by **Li Shen Yang** and **[Lingsha Deng](https://github.com/lden0031)**. Both of us worked on design, code, experiments and slides.

The original assignment specifications and marking rubrics belong to Monash University and are not included.

Shared for portfolio purposes. No licence is granted for reuse of the code.
