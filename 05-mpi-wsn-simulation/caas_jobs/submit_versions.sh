#!/bin/bash
# Version comparison on the 5 CAAS grids, poll 200 us (baseline), 1 warm-up + 5 reps, same seeds.
# Two jobs per grid (each <= 10 min). Each comparison is done INSIDE one job, so the compared
# versions share exactly the same allocation and rank->host mapping:
#   job A: N1_B2, N2_B2          (Task 1: N1 vs N2, B2 fixed)          12 runs
#   job B: N2_B1, N2_B2, N2_B3   (Task 2: B1 vs B2 vs B3, N2 fixed)    18 runs (~7 min at 5x6)
# Placement: at most 8 MPI tasks per node, 1 CPU/task. Jobs run one after another (afterok chain).
# usage (on CAAS, in ~/lab3):  bash CAAS_JOB/submit_versions.sh [dependency-job-id] ["<rows>x<cols>:<task1|task2> ..."]
#   the optional 2nd argument submits only the listed groups, e.g. "5x6:task1 2x2:task2"
set -euo pipefail
cd ~/lab3
prev=${1:-}; ONLY=${2:-}
for g in "2 2" "3 3" "4 4" "4 6" "5 6"; do
  set -- $g; NT=$(( $1 * $2 + 1 ))
  for grp in "task1:N1_B2 N2_B2" "task2:N2_B1 N2_B2 N2_B3"; do
    set -- $g; NAME=${grp%%:*}; VERS=${grp#*:}
    if [ -n "$ONLY" ] && [[ " $ONLY " != *" ${1}x${2}:${NAME} "* ]]; then continue; fi
    SPECS=""; for v in $VERS; do SPECS="$SPECS $v:$1:$2:200"; done
    dep=${prev:+--dependency=afterok:$prev}
    prev=$(sbatch --parsable $dep --job-name=lab3_04_ver_${1}x${2}_${NAME} --ntasks=$NT --ntasks-per-node=8 \
      --export=ALL,SET=04_versions_${1}x${2}_${NAME},SPECS="${SPECS# }",REPS=5,WARMUP=1,MAXTPN=8 \
      CAAS_JOB/lab3_run_set.job)
    echo "submitted $prev  ${1}x${2}  $NAME: $VERS"
  done
done
echo "last job: $prev"
