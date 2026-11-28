#!/bin/bash
# FIT3143 Lab 3 - Task 3 local (Docker) scalability runs. Resumable: completed runs are skipped.
#   Grid: 30 different node counts N, each as the most-square rows x cols (rows >= 2):
#         4 6 8 9 10 12 14 15 16 18 20 21 22 24 25 26 27 28 30 32 33 34 35 36 38 39 40 42 44 45
#   Line: 1x2 .. 1x31 (30 sizes)
#   1 warm-up + 5 repetitions (seed 2000+rep, same for every size), poll 200 us baseline, 20 cycles.
#   Every run: exit code, ACKs == nodes, C candidate check must pass, otherwise the script stops.
# NOTE: local runs are OVERSUBSCRIBED (up to 46 MPI processes x 7 threads on 12 logical CPUs);
#       label them as local/oversubscribed and never mix them with CAAS curves.
# usage: bash scripts/run_task3_local.sh [VERSION=N2_B2]        (from code/; expect ~2.5 hours)
set -u
cd "$(dirname "$0")/.."
V=${1:-N2_B2}
export OMP_WAIT_POLICY=PASSIVE
EXTRA=""; [ "$(id -u)" = "0" ] && EXTRA="--allow-run-as-root"
OUT=results_task3_local_${V}
mkdir -p "$OUT"
make > "$OUT/build.log" 2>&1 || { echo "BUILD FAILED"; exit 1; }
{ echo "version=$V date=$(date '+%F %T') host=$(hostname) nproc=$(nproc)"; mpirun --version | head -1
  md5sum *.c *.h Makefile; } > "$OUT/manifest_$(date +%Y%m%d_%H%M%S).txt"

SIZES=""
for N in 4 6 8 9 10 12 14 15 16 18 20 21 22 24 25 26 27 28 30 32 33 34 35 36 38 39 40 42 44 45; do
  m=1; for ((d = 2; d * d <= N; d++)); do (( N % d == 0 )) && m=$d; done
  SIZES="$SIZES $m:$((N / m))"
done
for n in $(seq 2 31); do SIZES="$SIZES 1:$n"; done

total=$(( 60 * 6 )); done_n=0; start=$(date +%s)
for rep in 0 1 2 3 4 5; do                       # rep 0 = warm-up; outer loop = interleaving over sizes
  for s in $SIZES; do
    IFS=: read -r M N <<< "$s"
    if (( rep == 0 )); then L=warm_${V}_${M}x${N}_P200; seed=2000; else L=${V}_${M}x${N}_P200_rep${rep}; seed=$((2000 + rep)); fi
    done_n=$((done_n + 1))
    if [ -s "$OUT/${L}_base_summary.csv" ] && ./tools/check_candidates "$OUT" "$L" >/dev/null 2>&1; then continue; fi
    timeout 300 mpirun --oversubscribe $EXTRA -np $((M * N + 1)) ./lab3_$V -m $M -n $N -P 200 -r $seed -c 20 \
        -o "$OUT" -L "$L" > "$OUT/$L.console" 2>&1 || { echo "ERROR: $L failed (see $OUT/$L.console)"; exit 1; }
    acks=$(awk -F, 'NR==1{for(i=1;i<=NF;i++)h[$i]=i} NR==2{print $h["acks"]}' "$OUT/${L}_base_summary.csv")
    [ "$acks" = "$((M * N))" ] || { echo "ERROR: $L ACKs $acks"; exit 1; }
    chk=$(./tools/check_candidates "$OUT" "$L") || { echo "ERROR: $L $chk"; exit 1; }
    el=$(( $(date +%s) - start ))
    printf "[%3d/%d %4dmin] %-28s %s\n" $done_n $total $((el / 60)) "$L" "$chk"
  done
done
echo "ALL TASK 3 LOCAL RUNS DONE -> $OUT"
