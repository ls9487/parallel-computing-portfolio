[English](README.md) | **中文** · [← 作品集](../README.zh-CN.md)

# 04 · CUDA GPU 图像旋转

在 GPU 上把 RGB 图像旋转任意角度，每个输出像素对应一个 CUDA 线程。接着测量时间到底花在哪里（kernel 还是 PCIe 拷贝），测试 pinned memory、CUDA streams 和 GPUDirect Storage（cuFile），并用 Nsight Systems 验证这些结论。

**技术：** CUDA C++17（`nvcc -O2 -arch=sm_89`）、Nsight Systems 2025.3.2、cuFile · **硬件：** NVIDIA RTX 4050 Laptop GPU（compute capability 8.9），Windows + Ubuntu WSL2

## 算法

![旋转算法](docs/figures/rotation-algorithm.png)

1. **扩大画布**，旋转后不会被裁掉：`W′ = ⌈|W cos θ| + |H sin θ|⌉`、`H′ = ⌈|W sin θ| + |H cos θ|⌉`。例如 1920×1080 旋转 37° 后变成 2184×2019。
2. **反向映射**：每个输出像素去算自己来自原图的哪个位置，这样不会出现空洞（正向映射会有空洞）。
3. **双线性插值**：在原图 2×2 的邻域上插值，RGB 每个通道各做一次；落在原图外的像素填黑。

每个输出像素都互相独立，所以这是 embarrassingly parallel 的问题。

## CUDA 设计

![Grid 与 block 映射](docs/figures/grid-block-mapping.png)

- `dim3 block(16,16)`、`grid(⌈W′/16⌉, ⌈H′/16⌉)`。每个线程计算 `x = blockIdx.x·blockDim.x + threadIdx.x`，超出图像范围就直接返回。
- Host 端流程：`cudaMalloc`（RAII 封装）→ H2D `cudaMemcpy` → kernel → D2H `cudaMemcpy` → `cudaDeviceSynchronize` → 和 CPU 参考结果比对（最大误差 ≤ 1）。
- 一个 256 线程的 block 以 8 个 32 线程的 warp 执行。CC 8.9 每个 SM 最多驻留 1,536 个线程，所以一个 SM 最多同时放 6 个我们的 block。一张 4K 图大约需要 17,000 个 block，要分好几波执行。

## 结果

| 实验 | 结论 |
|---|---|
| **GPU vs serial CPU**（64 次运行：8 种分辨率 × 4 种 block 形状 × 2 轮，64/64 正确） | 4K 下**端到端快约 101 倍**，单看 kernel 快 1,000 倍以上。这来自一次没有 drift 的运行，对比的是单线程 CPU，不能当成通用结论。 |
| **时间花在哪里**（H2D / kernel / D2H 分开计时，重复 30 次） | 4K 下**约 91% 的 pipeline 时间花在拷贝数据**，不在计算。按 Amdahl 定律，就算 kernel 时间降到 0，最多也只能快 1.1 倍。 |
| **Block 形状** | ≥ 1440p 时，两轮测量都是 **16×16** 的 kernel 最快，8×8 慢 20–43%。 |
| **Pinned host memory**（`cudaMallocHost`） | 批量吞吐量 **1080p 提升 27.5%、4K 提升 39.0%**（457 → 583、106 → 147 张/秒）。 |
| **两个 CUDA stream + `cudaMemcpyAsync`** | 没有比 pinned 同步拷贝更快。**Nsight Systems 显示拷贝和 kernel 完全没有重叠。** 可能的原因是 `asyncEngineCount = 1` 和重用 buffer 前的同步，但没有证实。 |
| **GPUDirect Storage**（cuFile，兼容模式，WSL2） | 读取 64 MiB：pageable 15.4 ms、pinned 14.1 ms、**cuFile 9.7 ms（比 pinned 快 1.44 倍）**。1 MiB 时反而是普通 pageable 最快。这个模式经过 CPU 中转，不是原生 GDS DMA。 |

![加速比与时间分解](docs/figures/speedup-breakdown.png)
![Nsight Systems：两个 stream 没有重叠](docs/figures/nsight-two-streams.png)

## 怎么保证测量可信

- **先试跑，再锁定测量协议。** 试跑数据绝不混进正式 CSV。
- 用**平衡顺序**（ABBA / ABCCBA）抵消发热造成的 drift；保留每次重复的原始 CSV，而不只是平均值。
- 每次运行都保存源码和可执行文件的 **SHA-256**、编译 log、运行前后的 `nvidia-smi`、CUDA 版本和终端 log。中断后，只有 hash 一致才接着跑。
- 不同 session、不同计时方法得到的数据集**从不合并**。一次受控的 A/B 重测解释了其中两组数据为什么对不上。
- 笔记本的 CPU baseline 会因为 boost 和温度而漂移，所以 64 次运行中有 23 次被标记，不用于加速比结论，但数据没有删除。

## 编译与运行

```bash
nvcc -std=c++17 -O2 -arch=sm_89 src/image_rotation_paired_v3.cu       -o rotate_paired     # GPU vs CPU、block 形状
nvcc -std=c++17 -O2 -arch=sm_89 src/image_rotation_transfer_probe_v5.cu -o rotate_transfer   # H2D / kernel / D2H 计时
nvcc -std=c++17 -O2 -arch=sm_89 src/image_rotation_optimization_v6.cu  -o rotate_v6         # pageable vs pinned vs 2 streams
nvcc -std=c++17 -O2 -arch=sm_89 src/gds_pinned_benchmark_v2.cu -lcufile -o gds_bench      # 只能在 Linux / WSL2 上运行
```

每个实验的完整命令和参数在 [`scripts/`](scripts/) 里（Windows 用 `.cmd`，WSL2 用 `.sh`）。这些脚本要求 `.cu` 文件和脚本在同一个工作目录，所以要先把它们从 `src/` 复制出来。

## 文件

```
src/        CUDA 源码（旋转 v3/v5/v6、cuFile benchmark 和 smoke test）
scripts/    每个实验的运行、续跑和分析脚本
evidence/   按实验分类的原始 CSV、终端 log、测量协议、hash、Nsight 报告
tables/     图表背后的汇总 CSV
docs/       slides.pdf（31 页；后半部分是另一个题目：扩展 HPC 用于 AI 的伦理问题）、figures/
```
