#!/usr/bin/env python3
"""
FIT3143 Lab 3 - summarise simulation runs (analysis only; correctness is checked by check_candidates).

usage: python3 analyse_runs.py <out_prefix> <result_dir> [<result_dir> ...]
writes  <out_prefix>_runs.csv     one row per run (every run found: *_base_summary.csv)
        <out_prefix>_configs.csv  one row per configuration, warm-up runs (label contains 'warm') excluded

All delays are ROUND-TRIP times (proxy), in microseconds:
  rt_nb_*      neighbour request -> reply, measured by the requesting node during the simulation
  rt_report_*  congestion report -> base reply, measured by the reporting node
  term_ack_*   TERMINATE -> ACK, measured by the base (includes draining)
  cal_<TYPE>_same/cross  median over rank PAIRS of each pair's calibration ping-pong median
               (sample unit = one rank pair; each pair median comes from calib_iters ping-pongs),
               split by same host (shared memory) / different hosts (network) via the logged rank->host map
  rt_report_same/cross, term_ack_same/cross: report->reply and TERMINATE->ACK split by whether the
               node shares a host with the base station
CPU: cpu_nodes_s = sum over node processes of CPU time (user+sys, all threads) during the
     simulation phase; cpu_base_s likewise for the base station. cpu_s_per_node_per_wall_s is CPU
     seconds per node per wall-clock second (a ratio; NOT a measured utilisation percentage).
mapping: rank->host signature of the run (hosts listed by world rank); runs compared within one job
     must have identical signatures.
"""
import csv, glob, os, re, sys, statistics as st

def pct(v, p):
    if not v: return ""
    v = sorted(v); return v[min(len(v) - 1, int(p * (len(v) - 1) + 0.5))]
def med(v): return st.median(v) if v else ""
def fmt(x): return f"{x:.3f}" if isinstance(x, float) else x

CAL_TYPES = ["NB_REQUEST", "NB_REPLY", "NB_DONE", "REPORT", "BASE_REPLY", "TICK", "TERMINATE", "ACK"]

def analyse(d, label):
    S = next(csv.DictReader(open(os.path.join(d, f"{label}_base_summary.csv"))))
    host, rt_nb, rt_nb_same, rt_nb_cross, rt_rep = {}, [], [], [], []
    rt_rep_loc, term_loc = {}, {}            # same/cross host -> samples
    cal = {}                       # (type, same/cross) -> [medians]
    cpu_nodes, pool_peak, wall = 0.0, 0, 0.0
    nodefiles = glob.glob(os.path.join(d, f"{label}_node_*.csv"))
    rows_by_file = {f: list(csv.DictReader(open(f))) for f in nodefiles}
    base_rows = list(csv.DictReader(open(os.path.join(d, f"{label}_base_rtt.csv"))))
    for rows in list(rows_by_file.values()) + [base_rows]:
        for r in rows:
            if r["kind"] == "event" and r["type"] == "host": host[int(r["peer"])] = r["detail"]
    def same(world_a, world_b):
        return "same" if host.get(world_a) is not None and host.get(world_a) == host.get(world_b) else "cross"
    for f, rows in rows_by_file.items():
        node = int(re.search(r"_node_(\d+)\.csv$", f).group(1)); me = node + 1
        for r in rows:
            k, t = r["kind"], r["type"]
            if k == "rtt" and t == "NB_REQ_REPLY":
                v = float(r["value_us"]); rt_nb.append(v)
                (rt_nb_same if same(me, int(r["peer"]) + 1) == "same" else rt_nb_cross).append(v)
            elif k == "rtt" and t == "REPORT_REPLY":
                v = float(r["value_us"]); rt_rep.append(v)
                rt_rep_loc.setdefault(same(me, 0), []).append(v)
            elif k == "calib":
                peer = int(r["peer"]); other = 0 if peer < 0 else peer + 1
                cal.setdefault((t, same(me, other)), []).append(float(r["value_us"]))
            elif k == "event" and t == "cpu":
                m = re.search(r"cpu_s=([\d.]+);wall_s=([\d.]+)", r["detail"])
                cpu_nodes += float(m.group(1)); wall = max(wall, float(m.group(2)))
            elif k == "event" and t == "send_pool":
                pool_peak = max(pool_peak, int(re.search(r"peak_in_flight=(\d+)", r["detail"]).group(1)))
    term, cpu_base = [], ""
    for r in base_rows:
        if r["kind"] == "rtt" and r["type"] == "TERMINATE_ACK":
            v = float(r["value_us"]); term.append(v)
            term_loc.setdefault(same(0, int(r["peer"]) + 1), []).append(v)
        elif r["kind"] == "calib": cal.setdefault((r["type"], same(0, int(r["peer"]) + 1)), []).append(float(r["value_us"]))
        elif r["kind"] == "event" and r["type"] == "cpu":
            cpu_base = float(re.search(r"cpu_s=([\d.]+)", r["detail"]).group(1))
    hosts = sorted(set(host.values()))
    row = {
        "dir": d, "label": label, "warmup": int("warm" in label),
        "node_version": S["node_version"], "base_version": S["base_version"],
        "rows": S["rows"], "cols": S["cols"], "nodes": S["nodes"], "mode": S["mode"], "seed": S["seed"],
        "poll_us": S.get("poll_us", "200"), "cycles": S["cycles"], "period_sec": S["period_sec"],
        "hosts": len(hosts), "processes": len(host),
        "cross_host_nb_sample_share": "",
        "reports": S["reports_total"], "alerts_new": S["alerts_new"], "timeouts": S["timeouts_total"],
        "acks": S["acks"], "nb_requests": S["nb_requests_total"], "node_nb_msgs": S["node_nb_msgs_total"],
        "base_msgs_in": S["base_msgs_in"], "base_msgs_out": S["base_msgs_out"],
        "rt_nb_n": len(rt_nb), "rt_nb_median_us": med(rt_nb), "rt_nb_p95_us": pct(rt_nb, .95),
        "rt_nb_same_n": len(rt_nb_same), "rt_nb_same_median_us": med(rt_nb_same), "rt_nb_same_p95_us": pct(rt_nb_same, .95),
        "rt_nb_cross_n": len(rt_nb_cross), "rt_nb_cross_median_us": med(rt_nb_cross), "rt_nb_cross_p95_us": pct(rt_nb_cross, .95),
        "rt_report_n": len(rt_rep), "rt_report_median_us": med(rt_rep), "rt_report_p95_us": pct(rt_rep, .95),
        "term_ack_median_us": med(term), "term_ack_p95_us": pct(term, .95),
        **{f"rt_report_{l}_{s}": f(rt_rep_loc.get(l, [])) for l in ("same", "cross")
           for s, f in (("n", len), ("median_us", med), ("p95_us", lambda v: pct(v, .95)))},
        **{f"term_ack_{l}_{s}": f(term_loc.get(l, [])) for l in ("same", "cross")
           for s, f in (("n", len), ("median_us", med), ("p95_us", lambda v: pct(v, .95)))},
        "base_compute_mean_us": S["mean_compute_us"],
        "cpu_nodes_s": cpu_nodes, "cpu_base_s": cpu_base, "wall_s": wall,
        "cpu_s_per_node_per_wall_s": (cpu_nodes / int(S["nodes"]) / wall) if wall > 0 else "",
        "pool_peak": pool_peak,
        "mapping": "|".join(f"{w}:{host[w]}" for w in sorted(host)),
    }
    if rt_nb: row["cross_host_nb_sample_share"] = len(rt_nb_cross) / len(rt_nb)
    for t in CAL_TYPES:
        for loc in ("same", "cross"):
            row[f"cal_{t}_{loc}_median_us"] = med(cal.get((t, loc), []))
    return row

def main():
    if len(sys.argv) < 3:
        print(__doc__); return 2
    prefix, dirs = sys.argv[1], sys.argv[2:]
    runs = []
    for d in dirs:
        for s in sorted(glob.glob(os.path.join(d, "*_base_summary.csv"))):
            label = os.path.basename(s)[:-len("_base_summary.csv")]
            try: runs.append(analyse(d, label))
            except (OSError, KeyError, ValueError, StopIteration, AttributeError) as e:
                print(f"skip {d}/{label}: {e}")
    if not runs: print("no runs found"); return 1
    keys = list(runs[0].keys())
    with open(prefix + "_runs.csv", "w", newline="") as f:
        w = csv.DictWriter(f, keys); w.writeheader()
        for r in runs: w.writerow({k: fmt(v) for k, v in r.items()})
    cfgkey = ("node_version", "base_version", "rows", "cols", "nodes", "mode", "poll_us", "period_sec", "cycles")
    groups = {}
    for r in runs:
        if not r["warmup"]: groups.setdefault(tuple(r[k] for k in cfgkey), []).append(r)
    out = []
    for key, rs in groups.items():
        o = dict(zip(cfgkey, key)); o["reps"] = len(rs)
        o["mappings_identical"] = int(len({r["mapping"] for r in rs}) == 1)
        for m in ("rt_nb_median_us", "rt_nb_p95_us", "rt_nb_same_median_us", "rt_nb_same_p95_us", "rt_nb_same_n",
                  "rt_nb_cross_median_us", "rt_nb_cross_p95_us", "rt_nb_cross_n", "cross_host_nb_sample_share",
                  "rt_report_median_us", "rt_report_p95_us", "rt_report_same_median_us", "rt_report_cross_median_us",
                  "rt_report_same_n", "rt_report_cross_n", "term_ack_median_us", "term_ack_same_median_us", "term_ack_cross_median_us", "cpu_nodes_s", "cpu_base_s",
                  "cpu_s_per_node_per_wall_s", "reports", "rt_nb_n", "rt_report_n", "timeouts", "pool_peak",
                  "cal_NB_REQUEST_same_median_us", "cal_NB_REQUEST_cross_median_us",
                  "cal_REPORT_same_median_us", "cal_REPORT_cross_median_us"):
            vals = [float(r[m]) for r in rs if r[m] != ""]
            o[m + "_median_of_reps"] = med(vals)
            o[m + "_min"] = min(vals) if vals else ""
            o[m + "_max"] = max(vals) if vals else ""
        out.append(o)
    with open(prefix + "_configs.csv", "w", newline="") as f:
        w = csv.DictWriter(f, list(out[0].keys())); w.writeheader()
        for o in sorted(out, key=lambda o: (o["node_version"], o["base_version"], int(o["nodes"]), o["rows"], int(o["poll_us"]))):
            w.writerow({k: fmt(v) for k, v in o.items()})
    print(f"{len(runs)} runs, {len(out)} configurations -> {prefix}_runs.csv, {prefix}_configs.csv")
    return 0

if __name__ == "__main__":
    sys.exit(main())
