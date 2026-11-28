#!/bin/bash
# Task 3 scalability on CAAS with the chosen final VERSION, poll 200 us (baseline), 1 warm-up + 5 reps.
# One job per node count: grid and line with the same number of charging nodes in the same job
# (2x2 & 1x4, 3x3 & 1x9, 4x4 & 1x16, 4x6 & 1x24, 5x6 & 1x30), at most 8 MPI tasks per node, 1 CPU/task.
# usage (on CAAS, in ~/lab3):  bash CAAS_JOB/submit_task3.sh VERSION [dependency-job-id]
set -euo pipefail
cd ~/lab3
V=${1:?usage: submit_task3.sh VERSION [dep]}; prev=${2:-}
for g in "2 2" "3 3" "4 4" "4 6" "5 6"; do
  set -- $g; N=$(( $1 * $2 )); NT=$(( N + 1 ))
  dep=${prev:+--dependency=afterok:$prev}
  prev=$(sbatch --parsable $dep --job-name=lab3_05_t3_N${N} --ntasks=$NT --ntasks-per-node=8 \
    --export=ALL,SET=05_task3_N${N},SPECS="$V:$1:$2:200 $V:1:$N:200",REPS=5,WARMUP=1,MAXTPN=8 \
    CAAS_JOB/lab3_run_set.job)
  echo "submitted $prev  ${1}x${2} + 1x${N}  $V"
done
echo "last job: $prev"
