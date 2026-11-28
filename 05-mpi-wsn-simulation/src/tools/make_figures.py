#!/usr/bin/env python3
"""
FIT3143 Lab 3 - figures for the slides (static PNG, 16:9 friendly).
usage: python3 make_figures.py <outdir> --local <task3_local_configs.csv>
           [--poll <poll_configs.csv>] [--task1 <task1_configs.csv>] [--task2 <task2_configs.csv>]
           [--caas <caas_task3_configs.csv>]
Every value plotted is a median across the formal repetitions' run-level medians; the shaded band
is the min-max of those run-level medians. All delays are ROUND-TRIP (proxy) times in microseconds.
"""
import argparse, csv, os
import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

SURF, INK, INK2, GRID = "#fcfcfb", "#0b0b0b", "#52514e", "#e4e3df"
C = ["#2a78d6", "#eb6834", "#1baf7a"]          # validated categorical slots 1-3 (light)
plt.rcParams.update({
    "figure.facecolor": SURF, "axes.facecolor": SURF, "savefig.facecolor": SURF,
    "axes.edgecolor": GRID, "axes.labelcolor": INK2, "xtick.color": INK2, "ytick.color": INK2,
    "text.color": INK, "font.size": 11, "axes.titlesize": 12, "axes.titleweight": "bold",
    "axes.grid": True, "grid.color": GRID, "grid.linewidth": 0.8,
    "axes.spines.top": False, "axes.spines.right": False, "legend.frameon": False,
})

def load(p):
    return list(csv.DictReader(open(p))) if p and os.path.exists(p) else []
def val(r, k):
    v = r.get(k + "_median_of_reps", "")
    return float(v) if v not in ("", None) else None
def rng(r, k):
    a, b = r.get(k + "_min", ""), r.get(k + "_max", "")
    return (float(a), float(b)) if a and b else (None, None)

def series(rows, key, pred):
    rs = sorted([r for r in rows if pred(r)], key=lambda r: int(r["nodes"]))
    xs, ys, lo, hi = [], [], [], []
    for r in rs:
        y = val(r, key)
        if y is None: continue
        a, b = rng(r, key)
        xs.append(int(r["nodes"])); ys.append(y); lo.append(a if a is not None else y); hi.append(b if b is not None else y)
    return xs, ys, lo, hi

def plot_lines(ax, items, ylabel, label_end=False, logy=False):
    for i, (name, (xs, ys, lo, hi)) in enumerate(items):
        if not xs: continue
        ax.fill_between(xs, lo, hi, color=C[i], alpha=0.12, linewidth=0)
        ax.plot(xs, ys, color=C[i], linewidth=2, marker="o", markersize=4, label=name)
        if label_end:
            ax.annotate(name, (xs[-1], ys[-1]), xytext=(6, 0), textcoords="offset points",
                        color=INK2, fontsize=9, va="center")
    ax.set_ylabel(ylabel)
    if logy:
        ax.set_yscale("log")
    else:
        top = max([max(it[1][1] + it[1][3]) for it in items if it[1][0]] + [1])
        ax.set_ylim(0, top * 1.32)                      # headroom for the legend row
    if len([1 for it in items if it[1][0]]) > 1:
        ax.legend(loc="upper center", ncol=len(items), fontsize=9, handlelength=1.6, columnspacing=1.0)

def save(fig, outdir, name, note):
    fig.text(0.01, 0.01, note, fontsize=8, color=INK2, ha="left", va="bottom")
    fig.tight_layout(rect=(0, 0.04, 1, 1))
    p = os.path.join(outdir, name); fig.savefig(p, dpi=170); plt.close(fig); print("wrote", p)

def task3_runtime(rows, outdir, env, fname):
    grid = lambda r: r["rows"] != "1"; line = lambda r: r["rows"] == "1"
    fig, axs = plt.subplots(1, 3, figsize=(13.5, 4.3))
    for ax, (key, title, lg) in zip(axs, [("rt_nb_median_us", "Neighbour REQUEST → REPLY", False),
                                      ("rt_report_median_us", "REPORT → BASE_REPLY", False),
                                      ("term_ack_median_us", "TERMINATE → ACK (incl. draining, log scale)", True)]):
        plot_lines(ax, [("2D grid", series(rows, key, grid)), ("Line", series(rows, key, line))], "Round-trip time (µs)", logy=lg)
        ax.set_title(title, loc="left"); ax.set_xlabel("Charging nodes (N)")
    fig.suptitle(f"Runtime round-trip delay vs network size — {env}", x=0.01, ha="left", fontsize=13, fontweight="bold")
    save(fig, outdir, fname, "Median of 5 runs' medians; band = min–max of run medians. N2+B2, poll 200 µs, 20 cycles, 6 ports/node. Round-trip proxy, not one-way latency.")

CAL = [("NB_REQUEST", "Neighbour REQUEST"), ("NB_REPLY", "Neighbour REPLY"), ("NB_DONE", "DONE"),
       ("REPORT", "REPORT"), ("BASE_REPLY", "BASE_REPLY"), ("TICK", "TICK"), ("TERMINATE", "TERMINATE"), ("ACK", "ACK")]

def task3_calib(rows, outdir, env, fname, loc="same"):
    grid = lambda r: r["rows"] != "1"; line = lambda r: r["rows"] == "1"
    fig, axs = plt.subplots(2, 4, figsize=(13.5, 6.2), sharey=True)
    tops = []
    for ax, (t, title) in zip(axs.flat, CAL):
        k = f"cal_{t}_{loc}_median_us"
        # configs csv only carries a few cal columns aggregated; compute from runs if needed
        items = [("2D grid", series(rows, k, grid)), ("Line", series(rows, k, line))]
        plot_lines(ax, items, "")
        if ax.get_legend(): ax.get_legend().remove()
        tops.extend(max(it[1][3]) for it in items if it[1][0])
        ax.set_title(title, loc="left"); ax.set_xlabel("Charging nodes (N)")
    axs[0, 0].set_ylim(0, max(tops) * 1.32)              # shared y: one headroom for all panels
    axs[0, 0].legend(loc="upper left", ncol=2, fontsize=9)
    for ax in axs[:, 0]: ax.set_ylabel("Ping-pong RTT (µs)")
    fig.suptitle(f"Per-message-type calibration round trip vs network size — {env}", x=0.01, ha="left", fontsize=13, fontweight="bold")
    save(fig, outdir, fname, f"Calibration ping-pong with each type's real payload and real sender/receiver pair ({loc}-host pairs); median over rank pairs, median of 5 runs.")

def runs_to_configs(runs_csv):
    """aggregate every cal_* column (not all are in *_configs.csv) from the runs file"""
    import statistics as st
    rows = [r for r in load(runs_csv) if r.get("warmup") == "0"]
    groups = {}
    for r in rows: groups.setdefault((r["node_version"], r["base_version"], r["rows"], r["cols"], r["poll_us"]), []).append(r)
    out = []
    for (nv, bv, ro, co, p), rs in groups.items():
        o = {"node_version": nv, "base_version": bv, "rows": ro, "cols": co, "nodes": rs[0]["nodes"], "poll_us": p}
        for k in rs[0]:
            if k.startswith(("cal_", "rt_", "term_", "cpu_", "cross_host")):
                v = [float(r[k]) for r in rs if r[k] not in ("", None)]
                if v:
                    o[k + "_median_of_reps"] = st.median(v); o[k + "_min"] = min(v); o[k + "_max"] = max(v)
        out.append(o)
    return out

def poll_fig(rows, outdir):
    rows = sorted(rows, key=lambda r: int(r["poll_us"]))
    ps = [r["poll_us"] + " µs" for r in rows]
    fig, axs = plt.subplots(1, 2, figsize=(12, 4.3))
    w = 0.36; x = range(len(rows))
    for i, (k, name) in enumerate([("rt_nb_same_median_us", "Same host"), ("rt_nb_cross_median_us", "Cross host")]):
        ys = [val(r, k) for r in rows]
        bars = axs[0].bar([xi + (i - 0.5) * w for xi in x], ys, width=w - 0.03, color=C[i], label=name)
        for b, y in zip(bars, ys): axs[0].annotate(f"{y:.0f}", (b.get_x() + b.get_width() / 2, y), xytext=(0, 3),
                                                  textcoords="offset points", ha="center", fontsize=9, color=INK2)
    axs[0].set_xticks(list(x)); axs[0].set_xticklabels(ps); axs[0].set_xlabel("Idle poll sleep")
    axs[0].set_ylabel("Neighbour REQUEST→REPLY RTT (µs)"); axs[0].legend(loc="upper left")
    axs[0].set_title("Latency", loc="left")
    cpu = [val(r, "cpu_s_per_node_per_wall_s") for r in rows]
    bars = axs[1].bar(list(x), cpu, width=0.5, color=C[0])
    for b, y in zip(bars, cpu): axs[1].annotate(f"{y:.3f}", (b.get_x() + b.get_width() / 2, y), xytext=(0, 3),
                                               textcoords="offset points", ha="center", fontsize=9, color=INK2)
    axs[1].set_xticks(list(x)); axs[1].set_xticklabels(ps); axs[1].set_xlabel("Idle poll sleep")
    axs[1].set_ylabel("CPU seconds per node per wall second"); axs[1].set_title("CPU cost", loc="left")
    axs[1].set_ylim(0, 1.1)
    fig.suptitle("Poll interval trade-off — CAAS, 4×4 (17 MPI tasks, 6/6/5 on 3 nodes), N2+B2", x=0.01, ha="left", fontsize=13, fontweight="bold")
    save(fig, outdir, "fig_poll_tradeoff.png", "Same seeds and placement for all three settings; median of 3 runs' medians. CPU = process CPU time incl. OpenMP threads ÷ wall time (ratio, not utilisation %).")

def versions_fig(t1, t2, outdir):
    fig, axs = plt.subplots(1, 3, figsize=(14, 4.3))
    sel = lambda nv, bv: (lambda r: r["node_version"] == nv and r["base_version"] == bv)
    plot_lines(axs[0], [("N1 blocking", series(t1, "rt_nb_median_us", sel("N1", "B2"))),
                        ("N2 non-blocking", series(t1, "rt_nb_median_us", sel("N2", "B2")))], "Neighbour RTT (µs)")
    axs[0].set_title("Task 1: N1 vs N2 (B2 fixed)", loc="left"); axs[0].set_xlabel("Charging nodes (N)")
    plot_lines(axs[1], [("B1 blocking", series(t2, "rt_report_median_us", sel("N2", "B1"))),
                        ("B2 Iprobe", series(t2, "rt_report_median_us", sel("N2", "B2"))),
                        ("B3 Irecv+Testany", series(t2, "rt_report_median_us", sel("N2", "B3")))], "REPORT→BASE_REPLY RTT (µs)")
    axs[1].set_title("Task 2: B1 vs B2 vs B3 (N2 fixed)", loc="left"); axs[1].set_xlabel("Charging nodes (N)")
    plot_lines(axs[2], [("B1 blocking", series(t2, "cpu_base_s", sel("N2", "B1"))),
                        ("B2 Iprobe", series(t2, "cpu_base_s", sel("N2", "B2"))),
                        ("B3 Irecv+Testany", series(t2, "cpu_base_s", sel("N2", "B3")))], "Base station CPU seconds (20 s run)")
    axs[2].set_title("Task 2: base station CPU cost", loc="left"); axs[2].set_xlabel("Charging nodes (N)")
    fig.suptitle("Version comparison — CAAS, each comparison inside one job (identical rank→host mapping)", x=0.01, ha="left", fontsize=13, fontweight="bold")
    save(fig, outdir, "fig_versions.png", "Median of 5 runs' medians; band = min–max. Lower blocking-version latency is consistent with Open MPI polling inside blocking calls (B1 uses ~1 CPU-s per s); N2+B2 chosen as the overall trade-off.")


def caas_split(rows, outdir):
    """CAAS Task 3: same-host vs cross-host split; colour = topology, line style = location (secondary encoding)"""
    grid = lambda r: r["rows"] != "1"; line = lambda r: r["rows"] == "1"
    fig, axs = plt.subplots(1, 3, figsize=(14, 4.5))
    panels = [("rt_nb_{}_median_us", "Neighbour REQUEST → REPLY"), ("rt_report_{}_median_us", "REPORT → BASE_REPLY")]
    for ax, (pat, title) in zip(axs[:2], panels):
        top = 0
        for ci, (tname, pred) in enumerate([("2D grid", grid), ("Line", line)]):
            for loc, ls, mk in (("same", "-", "o"), ("cross", "--", "s")):
                xs, ys, lo, hi = series(rows, pat.format(loc), pred)
                if not xs: continue
                ax.fill_between(xs, lo, hi, color=C[ci], alpha=0.10, linewidth=0)
                ax.plot(xs, ys, color=C[ci], linestyle=ls, marker=mk, markersize=5, linewidth=2,
                        label=f"{tname}, {loc}-host")
                top = max(top, max(hi))
        cap = 1500                                       # keep the medians readable; wider bands are clipped (see note)
        ax.set_ylim(0, min(top * 1.38, cap)); ax.set_title(title, loc="left"); ax.set_xlabel("Charging nodes (N)")
        ax.set_ylabel("Round-trip time (µs)")
        ax.legend(loc="upper center", ncol=2, fontsize=8.5, handlelength=2.4, columnspacing=1.0)
    for ci, (tname, pred) in enumerate([("2D grid", grid), ("Line", line)]):
        xs, ys, lo, hi = series(rows, "cross_host_nb_sample_share", pred)
        axs[2].plot(xs, [y * 100 for y in ys], color=C[ci], marker="o", markersize=5, linewidth=2, label=tname)
    axs[2].set_ylim(0, 70); axs[2].set_title("Cross-host share of neighbour RTTs", loc="left")
    axs[2].set_xlabel("Charging nodes (N)"); axs[2].set_ylabel("Cross-host share (%)")
    axs[2].legend(loc="upper center", ncol=2, fontsize=9)
    fig.suptitle("CAAS Task 3 (5 grid + 5 line sizes): same-/cross-host RTTs change little with N; the cross-host share changes",
                 x=0.01, ha="left", fontsize=13, fontweight="bold")
    save(fig, outdir, "fig_task3_caas_split.png", "N2+B2, poll 200 µs, ≤8 MPI tasks/node (Slurm-balanced placement), 1 CPU/task; median of 5 runs' medians, band = min–max (y-axis capped at 1500 µs; one 3x3 report band reaches ~3200 µs). Same-host = both ranks on one compute node.")

def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("outdir"); ap.add_argument("--local"); ap.add_argument("--local_runs")
    ap.add_argument("--poll"); ap.add_argument("--task1"); ap.add_argument("--task2")
    ap.add_argument("--caas_runs")
    a = ap.parse_args(); os.makedirs(a.outdir, exist_ok=True)
    if a.local_runs:
        cfg = runs_to_configs(a.local_runs)
        task3_runtime(cfg, a.outdir, "local Docker (1 host, oversubscribed)", "fig_task3_local_runtime.png")
        task3_calib(cfg, a.outdir, "local Docker (1 host, oversubscribed)", "fig_task3_local_calibration.png", "same")
    if a.caas_runs:
        cfg = runs_to_configs(a.caas_runs)
        task3_runtime(cfg, a.outdir, "CAAS (≤8 tasks/node, 1 CPU/task)", "fig_task3_caas_runtime.png")
        task3_calib(cfg, a.outdir, "CAAS (≤8 tasks/node)", "fig_task3_caas_calibration_cross.png", "cross")
        task3_calib(cfg, a.outdir, "CAAS (≤8 tasks/node)", "fig_task3_caas_calibration_same.png", "same")
        caas_split(cfg, a.outdir)
    if a.poll: poll_fig(load(a.poll), a.outdir)
    if a.task1 and a.task2: versions_fig(runs_to_configs(a.task1), runs_to_configs(a.task2), a.outdir)

if __name__ == "__main__":
    main()
