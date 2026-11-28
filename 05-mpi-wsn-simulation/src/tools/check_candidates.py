#!/usr/bin/env python3
"""
FIT3143 Lab 3 - offline checker for the base station's candidate computation.

Independently replays <label>_base_reports.csv (in base receive order, using the base's own
receive times) with the locked rule from DESIGN_LOCKED.md section 1.3, and compares every
computed status/candidate list with what the base station actually replied.

usage: python3 check_candidates.py <outdir> <label>
exit code 0 = all reports match, 1 = mismatch, 2 = input problem
"""
import csv, sys, os

def neighbours(n, rows, cols):
    r, c = divmod(n, cols)
    out = []
    if r > 0: out.append(n - cols)
    if r < rows - 1: out.append(n + cols)
    if c > 0: out.append(n - 1)
    if c < cols - 1: out.append(n + 1)
    return out

def manhattan(a, b, cols):
    ra, ca = divmod(a, cols); rb, cb = divmod(b, cols)
    return abs(ra - rb) + abs(ca - cb)

def main():
    if len(sys.argv) != 3:
        print(__doc__); return 2
    outdir, label = sys.argv[1], sys.argv[2]
    try:
        with open(os.path.join(outdir, f"{label}_base_summary.csv")) as f:
            s = next(csv.DictReader(f))
        rows, cols = int(s["rows"]), int(s["cols"])
        thr = int(s["threshold"]); kports = int(s["k"])
        if rows < 1 or cols < 1 or thr < 1 or kports < thr:
            raise ValueError("out-of-range summary value")
        W = float(s["validity_sim_sec"]) / float(s["sim_sec_per_cycle"]) * float(s["period_sec"])
        with open(os.path.join(outdir, f"{label}_base_reports.csv")) as f:
            reports = list(csv.DictReader(f))
    except (OSError, StopIteration, KeyError, ValueError) as e:
        print(f"input problem: {e}"); return 2

    last_self, evid = {}, {}
    valid = lambda t, now: t is not None and now - t <= W
    mismatches = 0
    for rownum, rep in enumerate(reports, 1):
        try:
            now = float(rep["base_time_s"]); R = int(rep["node"])
            raw = rep["neighbours"]
            parts = raw.split("|") if raw != "" else []     # keeps empty entries ("||" is rejected)
            entries = []
            for e in parts:
                fields = e.split(":")
                if len(fields) != 3 or fields[0] == "" or fields[1] == "":
                    raise ValueError(f"bad neighbour entry '{e}'")
                n, fr, st = int(fields[0]), int(fields[1]), fields[2]
                if not 0 <= n < rows * cols or not ((st == "OK" and 0 <= fr <= kports) or (st == "UNKNOWN" and fr == -1)):
                    raise ValueError(f"bad neighbour entry '{e}'")
                entries.append((n, fr, st))
            if len(entries) != int(rep["n_nb"]):
                raise ValueError("neighbour entries != n_nb")
            if R < 0 or R >= rows * cols:
                raise ValueError("node out of range")
        except (ValueError, KeyError, TypeError) as e:
            print(f"input problem: bad report row {rownum}: {e}"); return 2
        last_self[R] = now; evid[R] = now
        for node, free, status in entries:
            if status == "OK" and free < thr:
                evid[node] = now
        NR = neighbours(R, rows, cols)
        cand = set()
        for n in NR:
            if valid(last_self.get(n), now):
                continue
            for x in neighbours(n, rows, cols):
                if x == R or x in NR or valid(evid.get(x), now):
                    continue
                cand.add(x)
        if cand:
            best = min(manhattan(R, x, cols) for x in cand)
            expect_status = "CANDIDATES"
            expect = sorted(x for x in cand if manhattan(R, x, cols) == best)
        else:
            expect_status, expect = "NONE_NEARBY", []
        try:
            got = [int(x) for x in rep["candidates"].split(";") if x != ""]
        except ValueError as e:
            print(f"input problem: bad candidates in row {rownum}: {e}"); return 2
        if rep["status"] != expect_status or got != expect:
            mismatches += 1
            fmt = lambda xs: ";".join(str(x) for x in xs)
            print(f"MISMATCH report {rep['report_id']} node {R} t={now:.3f}: "
                  f"base={rep['status']} [{fmt(got)}]  checker={expect_status} [{fmt(expect)}]")
    print(f"checked {len(reports)} reports, {mismatches} mismatches")
    return 1 if mismatches else 0

if __name__ == "__main__":
    sys.exit(main())
