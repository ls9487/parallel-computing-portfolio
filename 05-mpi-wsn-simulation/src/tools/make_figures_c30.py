#!/usr/bin/env python3
"""
FIT3143 Lab 3 - slide-sized figures for the CAAS 30 grid + 30 line experiment (Task 3).
usage: python3 make_figures_c30.py <outdir> <caas30_runs.csv> [n_reps_label]
Grid sizes with the same N (e.g. 2x6 and 3x4) are drawn as separate markers; the line joins the
median over shapes at each N. Larger fonts than make_figures.py (slides are recorded on video).
All delays are ROUND-TRIP times (proxy) measured by the sender, in microseconds.
"""
import os, sys, statistics as st
import matplotlib; matplotlib.use("Agg")
import matplotlib.pyplot as plt
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from make_figures import runs_to_configs, val, C, INK, INK2

plt.rcParams.update({"font.size": 15, "axes.titlesize": 16, "axes.labelsize": 15, "xtick.labelsize": 14,
                     "ytick.labelsize": 14, "legend.fontsize": 13})
GRID = lambda r: r["rows"] != "1"
LINE = lambda r: r["rows"] == "1"

def pts(rows, key, pred):
    out = []
    for r in rows:
        if not pred(r): continue
        y = val(r, key)
        if y is not None: out.append((int(r["nodes"]), y))
    return sorted(out)

def draw(ax, rows, key, pred, color, label, ls="-", mk="o", scale=1.0):
    p = pts(rows, key, pred)
    if not p: return 0
    xs = [x for x, _ in p]; ys = [y * scale for _, y in p]
    ax.scatter(xs, ys, color=color, s=22, marker=mk, alpha=0.75, zorder=3)
    byn = {}
    for x, y in zip(xs, ys): byn.setdefault(x, []).append(y)
    nx = sorted(byn); ny = [st.median(byn[x]) for x in nx]
    ax.plot(nx, ny, color=color, linestyle=ls, linewidth=2.4, label=label, zorder=2)
    return max(ys)

def save(fig, outdir, name, note):
    fig.text(0.01, 0.01, note, fontsize=11, color=INK2, ha="left", va="bottom")
    fig.tight_layout(rect=(0, 0.05, 1, 1))
    p = os.path.join(outdir, name); fig.savefig(p, dpi=150); plt.close(fig); print("wrote", p)

def split(rows, outdir, reps):
    fig, axs = plt.subplots(1, 3, figsize=(16, 5.2))
    for ax, (pat, title) in zip(axs[:2], [("rt_nb_{}_median_us", "Neighbour REQUEST → REPLY"),
                                          ("rt_report_{}_median_us", "REPORT → BASE_REPLY")]):
        top = 0
        for ci, (tn, pr) in enumerate([("Grid", GRID), ("Line", LINE)]):
            for loc, ls, mk in (("same", "-", "o"), ("cross", "--", "s")):
                top = max(top, draw(ax, rows, pat.format(loc), pr, C[ci], f"{tn}, {loc}-host", ls, mk))
        ax.set_ylim(0, min(top * 1.35, 2000)); ax.set_title(title, loc="left")
        ax.set_xlabel("Charging nodes (N)"); ax.set_ylabel("Round-trip time (µs)")
        ax.legend(loc="upper center", ncol=2, fontsize=11, handlelength=2.2, columnspacing=0.8)
    for ci, (tn, pr) in enumerate([("Grid", GRID), ("Line", LINE)]):
        draw(axs[2], rows, "cross_host_nb_sample_share", pr, C[ci], tn, scale=100)
    axs[2].set_ylim(0, 75); axs[2].set_title("Cross-host share of neighbour RTTs", loc="left")
    axs[2].set_xlabel("Charging nodes (N)"); axs[2].set_ylabel("Cross-host share (%)"); axs[2].legend(loc="upper left")
    save(fig, outdir, "fig_task3_caas30_split.png",
         f"CAAS, 30 grid + 30 line sizes, N2+B2, poll 200 µs, ≤8 tasks/machine, 1 CPU/task. Dots = median of {reps} measured runs per size; line = median over grid shapes with the same N. Round trip measured by the sender.")

CAL = [("NB_REQUEST", "Neighbour REQUEST"), ("NB_REPLY", "Neighbour REPLY"), ("NB_DONE", "DONE"), ("REPORT", "REPORT"),
       ("BASE_REPLY", "BASE_REPLY"), ("TICK", "TICK"), ("TERMINATE", "TERMINATE"), ("ACK", "ACK")]

def calib(rows, outdir, reps, loc):
    fig, axs = plt.subplots(2, 4, figsize=(16, 7.4), sharey=True, sharex=True)
    top = 0
    for ax, (t, title) in zip(axs.flat, CAL):
        for ci, (tn, pr) in enumerate([("Grid", GRID), ("Line", LINE)]):
            top = max(top, draw(ax, rows, f"cal_{t}_{loc}_median_us", pr, C[ci], tn))
        ax.set_title(title, loc="left")
    axs[0, 0].set_ylim(0, top * 1.25); axs[0, 0].legend(loc="lower left", ncol=2)
    for ax in axs[:, 0]: ax.set_ylabel("Ping-pong RTT (µs)")
    for ax in axs[1, :]: ax.set_xlabel("Charging nodes (N)")
    save(fig, outdir, f"fig_task3_caas30_calibration_{loc}.png",
         f"CAAS 30+30: calibration ping-pong per message type with its real datatype and real sender/receiver pair ({loc}-host pairs); median over pairs, median of {reps} runs.")

def runtime(rows, outdir, reps):
    fig, axs = plt.subplots(1, 3, figsize=(16, 5.2))
    for ax, (k, title, lg) in zip(axs, [("rt_nb_median_us", "Neighbour REQUEST → REPLY", False),
                                         ("rt_report_median_us", "REPORT → BASE_REPLY", False),
                                         ("term_ack_median_us", "TERMINATE → ACK (incl. draining)", True)]):
        top = 0
        for ci, (tn, pr) in enumerate([("Grid", GRID), ("Line", LINE)]):
            top = max(top, draw(ax, rows, k, pr, C[ci], tn))
        if lg: ax.set_yscale("log")
        else: ax.set_ylim(0, top * 1.3)
        ax.set_title(title, loc="left"); ax.set_xlabel("Charging nodes (N)"); ax.set_ylabel("Round-trip time (µs)")
        ax.legend(loc="upper left")
    save(fig, outdir, "fig_task3_caas30_runtime.png",
         f"CAAS 30+30, N2+B2, poll 200 µs; dots = median of {reps} runs per size; line = median over shapes with the same N.")

def summary(rows):
    def rngs(key, pred, scale=1.0):
        v = [val(r, key) for r in rows if pred(r) and val(r, key) is not None]
        return (min(v) * scale, max(v) * scale) if v else (None, None)
    multi = lambda pr: (lambda r: pr(r) and val(r, "cross_host_nb_sample_share") not in (None, 0.0))
    out = {}
    for name, pr in (("grid", GRID), ("line", LINE)):
        out[name] = dict(n=sum(1 for r in rows if pr(r)),
                         same=rngs("rt_nb_same_median_us", pr), cross=rngs("rt_nb_cross_median_us", pr),
                         share=rngs("cross_host_nb_sample_share", multi(pr), 100),
                         rep=rngs("rt_report_median_us", pr), term=rngs("term_ack_median_us", pr),
                         cal_rep=rngs("cal_REPORT_cross_median_us", pr), cal_nb=rngs("cal_NB_REQUEST_cross_median_us", pr),
                         cal_rep_same=rngs("cal_REPORT_same_median_us", pr),
                         )
        raw = [r for r in RAW if pr(r)]
        out[name]["executions"] = len(raw); out[name]["measured"] = sum(1 for r in raw if r["warmup"] == "0")
        out[name]["timeouts"] = sum(int(float(r["timeouts"] or 0)) for r in raw)
        out[name]["pool_peak"] = max(int(float(r["pool_peak"] or 0)) for r in raw)
        r30 = {}
        for r in raw:
            if r["nodes"] == "30" and r["warmup"] == "0": r30.setdefault(r["rows"] + "x" + r["cols"], []).append(float(r["reports"]))
        out[name]["reports30_median"] = {k: st.median(v) for k, v in r30.items()}
    return out

def local_calib(rows, outdir):
    fig, axs = plt.subplots(2, 4, figsize=(16, 7.4), sharey=True, sharex=True)
    top = 0
    for ax, (t, title) in zip(axs.flat, CAL):
        for ci, (tn, pr) in enumerate([("Grid", GRID), ("Line", LINE)]):
            top = max(top, draw(ax, rows, f"cal_{t}_same_median_us", pr, C[ci], tn))
        ax.set_title(title, loc="left")
    axs[0, 0].set_ylim(0, top * 1.2); axs[0, 0].legend(loc="upper left", ncol=2)
    for ax in axs[:, 0]: ax.set_ylabel("Ping-pong RTT (µs)")
    for ax in axs[1, :]: ax.set_xlabel("Charging nodes (N)")
    save(fig, outdir, "fig_task3_local30_calibration.png",
         "Local Docker (1 host, Open MPI 4.1.2, 12 logical CPUs): 30 grid sizes N = 4–45 and 30 line sizes 1×2–1×31; calibration ping-pong per message type, median of 5 runs.")

if __name__ == "__main__" and len(sys.argv) > 1 and sys.argv[1] == "--local":
    os.makedirs(sys.argv[2], exist_ok=True); local_calib(runs_to_configs(sys.argv[3]), sys.argv[2]); sys.exit(0)

if __name__ == "__main__":
    outdir, runs = sys.argv[1], sys.argv[2]; reps = sys.argv[3] if len(sys.argv) > 3 else "3"
    os.makedirs(outdir, exist_ok=True)
    rows = runs_to_configs(runs)
    import csv; RAW = list(csv.DictReader(open(runs)))
    split(rows, outdir, reps); calib(rows, outdir, reps, "cross"); calib(rows, outdir, reps, "same"); runtime(rows, outdir, reps)
    import json; print(json.dumps(summary(rows), indent=1))
