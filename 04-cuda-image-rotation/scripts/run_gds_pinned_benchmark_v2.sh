#!/usr/bin/env bash
# Use case: On Ubuntu WSL2 in applied#2, build + run 3-way file-to-GPU
# comparison: pageable pread+H2D, pinned pread+H2D, cuFile COMPAT.
# Does NOT require Docker, copying CUDA source, or a native GDS setup.
# Overwrites ONLY these dedicated files:
#   /work/fit3143_gds_benchmark_v2_input_64MiB.bin (64 MiB)
#   ./gds_pinned_benchmark_v2.csv
#   ./gds_pinned_benchmark_v2.log
#   ./gds_pinned_benchmark_v2 (executable)
set -euo pipefail
cd "$(dirname "$0")"
if [[ ! -d /work || ! -w /work ]]; then
  echo 'ERROR: /work is not writable. Once: sudo mkdir -p /work && sudo chown "$USER:$(id -gn)" /work' >&2
  exit 2
fi
printf 'Input filesystem: '
findmnt -T /work -o SOURCE,FSTYPE -n
if [[ "$(findmnt -T /work -o FSTYPE -n)" != 'ext4' ]]; then
  echo 'ERROR: /work must be on native Ubuntu ext4 (not Windows /mnt/c).' >&2
  exit 2
fi
NVCC=/usr/local/cuda-13.3/bin/nvcc
if [[ ! -x "$NVCC" ]]; then
  echo "ERROR: CUDA 13.3 compiler unavailable: $NVCC" >&2
  exit 2
fi
if [[ ! -f gds_pinned_benchmark_v2.cu ]]; then
  echo 'ERROR: Place gds_pinned_benchmark_v2.cu alongside this script.' >&2
  exit 2
fi
"$NVCC" -std=c++17 -O2 -arch=sm_89 \
  gds_pinned_benchmark_v2.cu -lcufile -o gds_pinned_benchmark_v2
export CUFILE_FORCE_COMPAT_MODE=true
export CUFILE_SKIP_TOPOLOGY_DETECTION=true
./gds_pinned_benchmark_v2 2>&1 | tee gds_pinned_benchmark_v2.log
