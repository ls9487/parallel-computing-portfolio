**English** | [中文](README.zh-CN.md) · [← Portfolio](../README.md)

# 04 · GPU Image Rotation with CUDA

Rotate RGB images by any angle on the GPU, one CUDA thread per output pixel. Then measure where the time actually goes (kernel vs PCIe copies), test pinned memory, CUDA streams and GPUDirect Storage (cuFile), and verify the claims with Nsight Systems.

**Tech:** CUDA C++17 (`nvcc -O2 -arch=sm_89`), Nsight Systems 2025.3.2, cuFile · **Hardware:** NVIDIA RTX 4050 Laptop GPU (compute capability 8.9), Windows + Ubuntu WSL2

## Algorithm

![Rotation algorithm](docs/figures/rotation-algorithm.png)

1. **Expanded canvas** so nothing is clipped: `W′ = ⌈|W cos θ| + |H sin θ|⌉`, `H′ = ⌈|W sin θ| + |H cos θ|⌉`. For example, 1920×1080 at 37° becomes 2184×2019.
2. **Inverse mapping:** each output pixel computes where it came from in the source, which leaves no holes (forward mapping would).
3. **Bilinear interpolation** over the 2×2 source neighbourhood, per RGB channel. Pixels that fall outside the source are filled black.

Every output pixel is independent, so the problem is embarrassingly parallel.

## CUDA design

![Grid and block mapping](docs/figures/grid-block-mapping.png)

- `dim3 block(16,16)` and `grid(⌈W′/16⌉, ⌈H′/16⌉)`. Each thread computes `x = blockIdx.x·blockDim.x + threadIdx.x` and returns early if it falls outside the image.
- Host flow: `cudaMalloc` (RAII wrapper) → H2D `cudaMemcpy` → kernel → D2H `cudaMemcpy` → `cudaDeviceSynchronize` → compare with the CPU reference (max error ≤ 1).
- A 256-thread block runs as 8 warps of 32. On CC 8.9 an SM holds at most 1,536 threads, so at most 6 of our blocks fit on one SM. A 4K frame needs about 17,000 blocks, which run in waves.

## Results

| Experiment | Finding |
|---|---|
| **GPU vs serial CPU** (64 runs, 8 resolutions × 4 block shapes × 2 rounds, 64/64 correct) | 4K: **about 101× faster end-to-end**, and the kernel alone is over 1,000× faster. This comes from one drift-free run against a single-threaded CPU baseline, so it is not a general claim. |
| **Where the time goes** (H2D / kernel / D2H timed separately, 30 repeats) | At 4K, **about 91% of pipeline time is spent copying data**, not computing. By Amdahl's law, even a zero-time kernel would give at most 1.1×. |
| **Block shape** | At ≥ 1440p, **16×16** gave the fastest kernel in both rounds. 8×8 was 20–43% slower. |
| **Pinned host memory** (`cudaMallocHost`) | Batch throughput **+27.5% at 1080p, +39.0% at 4K** (457 → 583 and 106 → 147 images/s). |
| **Two CUDA streams + `cudaMemcpyAsync`** | No improvement over pinned synchronous copies. **Nsight Systems showed zero copy/kernel overlap.** Likely causes are `asyncEngineCount = 1` and synchronising before reusing buffers, but these were not proven. |
| **GPUDirect Storage (cuFile, compatibility mode, WSL2)** | Reading 64 MiB: pageable 15.4 ms, pinned 14.1 ms, **cuFile 9.7 ms (1.44× vs pinned)**. At 1 MiB plain pageable reads were fastest. This mode is CPU-staged, not native GDS DMA. |

![Speedup and time breakdown](docs/figures/speedup-breakdown.png)
![Nsight Systems: two streams, no overlap](docs/figures/nsight-two-streams.png)

## How the measurements were kept honest

- **Pilot first, then a locked protocol.** Pilot data never goes into formal CSVs.
- **Counterbalanced order** (ABBA / ABCCBA) to cancel out thermal drift. Raw per-repeat CSVs are kept, not just averages.
- Every run saves the source and executable **SHA-256**, the compile log, `nvidia-smi` before and after, the CUDA version and the terminal log. Interrupted runs are resumed only when the hashes match.
- Datasets from different sessions and timing methods are **never pooled**. A controlled A/B rerun showed why two of them disagreed.
- The CPU baseline drifts on a laptop (boost and thermals), so 23 of 64 runs were flagged and excluded from speedup claims, without deleting the data.

## Build and run

```bash
nvcc -std=c++17 -O2 -arch=sm_89 src/image_rotation_paired_v3.cu       -o rotate_paired     # GPU vs CPU, block shapes
nvcc -std=c++17 -O2 -arch=sm_89 src/image_rotation_transfer_probe_v5.cu -o rotate_transfer   # H2D / kernel / D2H timing
nvcc -std=c++17 -O2 -arch=sm_89 src/image_rotation_optimization_v6.cu  -o rotate_v6         # pageable vs pinned vs 2 streams
nvcc -std=c++17 -O2 -arch=sm_89 src/gds_pinned_benchmark_v2.cu -lcufile -o gds_bench      # Linux / WSL2 only
```

The exact command lines and arguments for each experiment are in [`scripts/`](scripts/) (`.cmd` for Windows, `.sh` for WSL2). The scripts expect the `.cu` files in the same working directory, so copy them out of `src/` first.

## Files

```
src/        CUDA sources (rotation v3/v5/v6, cuFile benchmark and smoke test)
scripts/    run, resume and analysis scripts for each experiment
evidence/   raw CSVs, terminal logs, protocols, hashes, Nsight reports, per experiment
tables/     summary CSVs behind the charts
docs/       slides.pdf (31 slides; the second half covers an ethics task on scaling HPC for AI), figures/
```
