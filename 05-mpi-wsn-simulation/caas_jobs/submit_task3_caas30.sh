#!/bin/bash
# Task 3 on CAAS with 30 grid sizes + 30 line sizes (N2+B2, poll 200 us, 1 warm-up + 3 measured runs).
# Grid: every m x n with 2 <= m <= n and m*n <= 30 (28 shapes) plus 6x5 and 7x4  -> 30 grid sizes
# Line: 1x2 ... 1x31                                                                -> 30 line sizes
# 12 jobs of 5 configurations each (~6-8 min per job, limit 10 min), at most 8 MPI tasks per node,
# at most 32 tasks per job, one job at a time (--dependency=afterany chain, W7 rules).
# usage (on CAAS, in ~/lab3):  bash CAAS_JOB/submit_task3_caas30.sh [dependency-job-id]
set -euo pipefail
cd ~/lab3
V=N2_B2; prev=${1:-}
CFGS=(
 "1:2 1:3 1:4 2:2 1:5"
 "1:6 2:3 1:7 1:8 2:4"
 "1:9 3:3 1:10 2:5 1:11"
 "1:12 2:6 3:4 1:13 1:14"
 "2:7 1:15 3:5 1:16 2:8"
 "4:4 1:17 1:18 2:9 3:6"
 "1:19 1:20 2:10 4:5 1:21"
 "3:7 1:22 2:11 1:23 1:24"
 "2:12 3:8 4:6 1:25 5:5"
 "1:26 2:13 1:27 3:9 1:28"
 "2:14 4:7 7:4 1:29 1:30"
 "2:15 3:10 5:6 6:5 1:31"
)
j=0
for g in "${CFGS[@]}"; do
  j=$((j + 1)); specs=""; maxnp=0
  for mn in $g; do
    IFS=: read -r M N <<< "$mn"; np=$(( M * N + 1 )); (( np > maxnp )) && maxnp=$np
    specs="$specs $V:$M:$N:200"
  done
  dep=${prev:+--dependency=afterany:$prev}
  prev=$(sbatch --parsable $dep --job-name=lab3_06_c30_j$(printf %02d $j) --ntasks=$maxnp --ntasks-per-node=8 \
    --export=ALL,SET=06_caas30_j$(printf %02d $j),SPECS="${specs# }",REPS=3,WARMUP=1,MAXTPN=8 \
    CAAS_JOB/lab3_run_set.job)
  echo "submitted $prev  job $j  tasks=$maxnp  [$g]"
done
echo "last job: $prev"
