#!/bin/bash
# Validity-window test (Task 2: "test with different predefined period values").
# N2+B2, 3x3 random mode, 20 cycles, period 1.0 s, validity 10 / 30 / 60 simulated s, seeds 2001-2003.
# Run from code/ inside Docker:  bash scripts/run_validity_local.sh   (~3.5 min)
set -u
cd "$(dirname "$0")/.." || exit 1
make -s >/dev/null || { echo "build failed"; exit 1; }
OUT=../LOCAL_OUTPUT/results_validity_$(date +%Y%m%d_%H%M%S); mkdir -p "$OUT"
export OMP_WAIT_POLICY=PASSIVE
echo "label,validity_sim_sec,reports_total,replies_candidates,replies_none_nearby,checker" > "$OUT/validity_summary.csv"
fail=0
for v in 10 30 60; do for s in 2001 2002 2003; do
  L=v${v}_s${s}
  mpirun --oversubscribe -np 10 ./lab3_N2_B2 -m 3 -n 3 -c 20 -p 1.0 -v $v -r $s -o "$OUT" -L $L > "$OUT/$L.console" 2>&1
  rc=$?
  chk=$(./tools/check_candidates "$OUT" $L 2>&1); crc=$?
  [ $rc -ne 0 ] || [ $crc -ne 0 ] && fail=1
  row=$(tail -1 "$OUT/${L}_base_summary.csv")
  # columns from base_summary.csv header
  vals=$(awk -F, -v r="$row" 'NR==1{for(i=1;i<=NF;i++)h[$i]=i; split(r,a,","); print a[h["reports_total"]]","a[h["replies_candidates"]]","a[h["replies_none_nearby"]]}' "$OUT/${L}_base_summary.csv")
  echo "$L,$v,$vals,\"$(echo "$chk" | tail -1)\"" >> "$OUT/validity_summary.csv"
  echo "$L exit=$rc checker=$crc  $(echo "$chk" | tail -1)"
done; done
cat "$OUT/validity_summary.csv"
[ $fail -eq 0 ] && echo "VALIDITY TEST PASSED" || echo "VALIDITY TEST FAILED"
