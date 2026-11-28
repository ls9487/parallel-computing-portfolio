#!/bin/bash
# FIT3143 Lab 3 - local correctness check (Docker / WSL).
# 1. builds all versions (build must succeed)
# 2. fixed 3x3 scenario with every version combination + explicit assertions that each expected
#    path happened (local redirect, base suggests node 2, no nodes nearby, expired -> 2;4;6,
#    N2-only: timeout/UNKNOWN report and cross-cycle report cancellation; N1: no timeouts)
# 3. random-mode grids/lines; every run: exit code 0, ACKs == nodes, ACK report counts == reports received
# 4. offline candidate check: tools/check_candidates (C, built by make) is mandatory and its exit code
#    is checked directly; tools/check_candidates.py (independent 2nd implementation) also runs if python3 exists
# usage: bash scripts/run_correctness.sh [all|scenario]     (from the code/ folder)
#   env LAUNCH=srun  -> launch with srun inside a Slurm allocation (CAAS); default mpirun --oversubscribe
#   env OUT=<dir>    -> output folder (default results_correctness_<timestamp>)
# exit code 0 only if every check passed
set -u
cd "$(dirname "$0")/.."
export OMP_WAIT_POLICY=PASSIVE
WHAT=${1:-all}
LAUNCH=${LAUNCH:-mpirun}
EXTRA=""; [ "$(id -u)" = "0" ] && EXTRA="--allow-run-as-root"
OUT=${OUT:-results_correctness_$(date +%Y%m%d_%H%M%S)}
mkdir -p "$OUT"
fail=0
pass() { printf "   PASS  %s\n" "$1"; }
bad()  { printf "   FAIL  %s\n" "$1"; fail=1; }
expect() { if eval "$2"; then pass "$1"; else bad "$1"; fi; }   # description, shell test

HAVE_PY=0; command -v python3 >/dev/null && HAVE_PY=1

make clean >/dev/null
if make > "$OUT/build.log" 2>&1; then echo "build OK ($(grep -c warning "$OUT/build.log") warnings)"
else echo "BUILD FAILED - see $OUT/build.log"; exit 1; fi


run() {   # version label rows cols extra-args...
  local v=$1 L=$2 m=$3 n=$4; shift 4
  local N=$((m*n))
  local cmd
  if [ "$LAUNCH" = "srun" ]; then cmd=(srun -n $((N+1))); else cmd=(mpirun --oversubscribe $EXTRA -np $((N+1))); fi
  timeout 180 "${cmd[@]}" ./lab3_$v -m $m -n $n -o "$OUT" -L "$L" "$@" > "$OUT/${L}.console" 2>&1
  local rc=$?
  echo "== $v $L: $(tail -1 "$OUT/${L}.console" | cut -c1-110)"
  expect "exit code 0" "[ $rc -eq 0 ]"
  local S="$OUT/${L}_base_summary.csv"
  expect "summary file written" "[ -s '$S' ]"
  if [ -s "$S" ]; then
    local acks reports
    acks=$(awk -F, 'NR==1{for(i=1;i<=NF;i++)h[$i]=i} NR==2{print $h["acks"]}' "$S")
    reports=$(awk -F, 'NR==1{for(i=1;i<=NF;i++)h[$i]=i} NR==2{print $h["reports_total"]}' "$S")
    expect "ACKs == $N nodes (got $acks)" "[ '$acks' = '$N' ]"
    local rows; rows=$(($(wc -l < "$OUT/${L}_base_reports.csv") - 1))
    expect "reports logged == reports counted ($rows)" "[ '$rows' = '$reports' ]"
  fi
  local chk crc
  chk=$(./tools/check_candidates "$OUT" "$L" 2>&1); crc=$?
  if [ $crc -ne 0 ]; then bad "candidate check (C) exit $crc: $(echo "$chk" | tail -3 | tr '\n' ' ')"
  elif echo "$chk" | grep -qE '^checked [0-9]+ reports, 0 mismatches$'; then pass "candidate check (C): $chk"
  else bad "candidate check (C) unexpected output: $chk"; fi
  if [ $HAVE_PY -eq 1 ]; then
    local pchk prc
    pchk=$(python3 -I tools/check_candidates.py "$OUT" "$L" 2>&1); prc=$?
    if [ $prc -eq 0 ] && [ "$pchk" = "$chk" ]; then pass "candidate check (python, independent) agrees"
    else bad "python checker exit $prc / disagrees: $pchk"; fi
  fi
}

scenario_asserts() {   # version label
  local v=$1 L=$2 E="$OUT/${2}_base_events.log"
  expect "path 1: never-congested node 5 never started an investigation" "! grep -q congestion_detected '$OUT/${L}_node_5.csv'"
  expect "path 2: at least one local redirect" "cat $OUT/${L}_node_*.csv | grep -q local_redirect"
  expect "path 3: node 0 told 'candidates 2'" "grep -qE 'from node 0 .*-> candidates 2\$' '$E'"
  expect "path 4: node 0 told 'no nodes available nearby'" "grep -qE 'from node 0 .*no nodes available nearby' '$E'"
  expect "path 5: after expiry node 0 told '2;4;6' (cycle 14-16)" "grep -qE 'from node 0 \(0,0\) cycle (14|15|16) .*candidates 2;4;6' '$E'"
  if [ "${v:0:2}" = "N2" ]; then
    expect "path 6: node 8 timeout -> UNKNOWN" "grep -q 'timeout' '$OUT/${L}_node_8.csv'"
    expect "path 6: base got node 8 report with 5 UNKNOWN" "grep -qE 'from node 8 .*5:-1:UNKNOWN' '$E'"
    expect "cross-cycle: node 2 report cancelled after recovery" "grep -q report_cancelled '$OUT/${L}_node_2.csv'"
    expect "cross-cycle: node 4 recovered -> cancelled" "grep -q 'report_cancelled,,18' '$OUT/${L}_node_4.csv'"
    expect "cross-cycle: node 4 made no local redirect for cycle 18" "! grep -q 'local_redirect,,18' '$OUT/${L}_node_4.csv'"
    expect "cross-cycle: base got no report from node 4" "! grep -qE 'REPORT [0-9]+ from node 4 ' '$E'"
  else
    expect "N1: no timeouts (blocking, no timeout by design)" "! cat $OUT/${L}_node_*.csv | grep -q ',timeout,'"
  fi
}

for v in N2_B2 N1_B2 N2_B1 N2_B3; do
  run $v scenario_${v} 3 3 -M scenario -c 24 -C 10
  scenario_asserts $v scenario_${v}
done
[ "$WHAT" = "scenario" ] || for v in N2_B2 N1_B2 N2_B1 N2_B3; do
  run $v random_${v}_4x5 4 5 -c 15 -p 0.3 -C 5
  run $v random_${v}_1x8 1 8 -c 15 -p 0.3 -C 5
  run $v random_${v}_1x1 1 1 -c 10 -p 0.3 -C 5
done
# checker self-test on corrupted input: a non-numeric threshold must give exit 2 (input problem)
first=$(ls "$OUT"/*_base_summary.csv | head -1); FL=$(basename "$first" _base_summary.csv)
mkdir -p "$OUT/_bad_input"
cp "$OUT/${FL}_base_reports.csv" "$OUT/_bad_input/bad_base_reports.csv"
awk -F, -v OFS=, 'NR==1{for(i=1;i<=NF;i++) if($i=="threshold") t=i} NR==2{$t="not-a-number"} {print}' "$first" > "$OUT/_bad_input/bad_base_summary.csv"
./tools/check_candidates "$OUT/_bad_input" bad > /dev/null; brc=$?
echo "== checker self-test (corrupted summary)"
expect "C checker rejects non-numeric threshold with exit 2 (got $brc)" "[ $brc -eq 2 ]"
# needs a report whose neighbour list is non-empty (a 1x1 grid has none)
R2=$(grep -l ':OK' "$OUT"/*_base_reports.csv | grep -v _bad_input | head -1); L2=$(basename "$R2" _base_reports.csv)
cp "$OUT/${L2}_base_summary.csv" "$OUT/_bad_input/bad2_base_summary.csv"
awk -F, -v OFS=, 'NR==1{for(i=1;i<=NF;i++) if($i=="neighbours") n=i} NR>1 && !done && $n ~ /:OK/ {sub(/:OK/, ":OK extra", $n); done=1} {print}' \
    "$R2" > "$OUT/_bad_input/bad2_base_reports.csv"
grep -q 'OK extra' "$OUT/_bad_input/bad2_base_reports.csv" || bad "self-test could not inject 'OK extra'"
./tools/check_candidates "$OUT/_bad_input" bad2 > /dev/null; brc=$?
expect "C checker rejects neighbour entry with trailing text ('OK extra') with exit 2 (got $brc)" "[ $brc -eq 2 ]"

[ $HAVE_PY -eq 0 ] && echo "NOTE: python3 not found - only the C candidate checker ran (the python one is an optional cross-check)"
echo "results in $OUT"
[ $fail -eq 0 ] && echo "ALL PASSED" || echo "SOME CHECKS FAILED"
exit $fail
