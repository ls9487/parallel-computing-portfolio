#!/bin/bash
# Poll-interval experiment: 4x4 (17 tasks), same placement as the CPU pilot (3 nodes: 6/6/5,
# enforced: --ntasks-per-node=6 and the job fails if any node actually holds more than 6),
# 1 CPU/task, poll 0 / 50 / 200 us, 1 warm-up + 3 repetitions with identical seeds, interleaved.
# usage (on CAAS, in ~/lab3):  bash CAAS_JOB/submit_poll_pilot.sh [dependency-job-id]
set -euo pipefail
cd ~/lab3
DEP=${1:+--dependency=afterok:$1}
sbatch --parsable $DEP --job-name=lab3_03_poll --nodes=3 --ntasks=17 --ntasks-per-node=6 \
  --export=ALL,SET=03_poll,SPECS="N2_B2:4:4:0 N2_B2:4:4:50 N2_B2:4:4:200",REPS=3,WARMUP=1,MAXTPN=6 \
  CAAS_JOB/lab3_run_set.job
