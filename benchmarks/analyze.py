#!/usr/bin/env python3
"""
analyze.py: summarize one OctoFS benchmark run directory.

Usage: python3 benchmarks/analyze.py [RUN_DIR]
RUN_DIR defaults to the most recently modified directory under
benchmarks/trials/.

No-fault runs (run_bench.sh): for each architecture and workload, latency
statistics over all successful operations of all trials, and throughput as
mean +/- stdev across trials.

Fault runs (run_fault.sh): MTTR per trial, then mean +/- stdev.  The kill
stalls one operation: the one in flight at the kill, or, if its reply was
already on its way, the next one.  So the stalled operation is the slower
of the first two operations that complete after the kill, and
MTTR = its completion time - the kill time.  inject_fault.py only kills a
worker that used CPU in the last 0.5 s, i.e. the one serving the client,
so every trial counts.  The coordinator's recovery line (reply-cache hits,
redispatched requests) is printed next to each trial for reference.
"""

import csv
import glob
import math
import os
import re
import statistics
import sys

TRIALS_ROOT = "benchmarks/trials"
RECOVERY_RE = re.compile(r"recovery: (\d+) reply-cache hit\(s\), "
                         r"(\d+) request\(s\) redispatched")


def load(path):
    """Return [(start_us, latency_us, status), ...] for every operation."""
    with open(path) as f:
        return [(int(r["start_us"]), int(r["latency_us"]), int(r["status"]))
                for r in csv.DictReader(f)]


def pct(sorted_vals, p):
    """Nearest-rank percentile of a sorted, non-empty list."""
    k = max(1, math.ceil(p / 100 * len(sorted_vals)))
    return sorted_vals[k - 1]


def mean_sd(vals):
    sd = statistics.stdev(vals) if len(vals) > 1 else 0.0
    return statistics.mean(vals), sd



def summarize(run_dir):
    groups = {}

    for path in glob.glob(os.path.join(run_dir, "*.csv")):
        m = re.fullmatch(
            r"(base|coord)_(read|write|mixed)(?:_c([0-9]+))?_t([0-9]+)\.csv",
            os.path.basename(path)
        )

        if m:
            arch, mode = m.group(1), m.group(2)
            clients = int(m.group(3) or 1)
            groups.setdefault((arch, mode, clients), []).append(path)

    if not groups:
        return False

    import matplotlib
    matplotlib.use("Agg")
    import matplotlib.pyplot as plt

    results = []

    metrics = [
        "ops_s", "mb_s", "mean_us",
        "p50_us", "p95_us", "p99_us"
    ]

    for (arch, mode, clients), paths in sorted(groups.items()):
        trials = []
        errors = 0

        for path in sorted(paths):
            rows = load(path)
            ok = [r for r in rows if r[2] == 0]
            errors += len(rows) - len(ok)

            if not ok:
                continue

            span = max(s + l for s, l, _ in rows) - min(
                s for s, _, _ in rows
            )

            if span <= 0:
                continue

            lats = sorted(l for _, l, _ in ok)
            ops_s = len(ok) * 1e6 / span

            trials.append([
                ops_s,
                ops_s * 4096 / 1e6,
                statistics.mean(lats),
                pct(lats, 50),
                pct(lats, 95),
                pct(lats, 99)
            ])

        if not trials:
            continue

        result = {
            "arch": arch,
            "mode": mode,
            "clients": clients,
            "trials": len(trials),
            "errors": errors
        }

        for i, metric in enumerate(metrics):
            mean, sd = mean_sd([t[i] for t in trials])
            result[metric + "_mean"] = mean
            result[metric + "_sd"] = sd

        results.append(result)

    if not results:
        return False

    results_dir = os.path.join(
        "benchmarks", "results", os.path.basename(os.path.normpath(run_dir))
    )
    os.makedirs(results_dir, exist_ok=True)
    summary = os.path.join(results_dir, "summary.csv")

    with open(summary, "w", newline="") as f:
        writer = csv.DictWriter(f, fieldnames=list(results[0]))
        writer.writeheader()
        writer.writerows(results)

    print(f"{'Arch':<8} {'Mode':<7} {'Clients':>7} "
          f"{'Ops/s':>12} {'MB/s':>10} "
          f"{'p50 us':>10} {'p99 us':>10}")

    for r in results:
        print(
            f"{r['arch']:<8} {r['mode']:<7} "
            f"{r['clients']:>7} "
            f"{r['ops_s_mean']:>12.1f} "
            f"{r['mb_s_mean']:>10.2f} "
            f"{r['p50_us_mean']:>10.1f} "
            f"{r['p99_us_mean']:>10.1f}"
        )

    figures = os.path.join(results_dir, "figures")
    os.makedirs(figures, exist_ok=True)

    plots = [
        ("ops_s", "Throughput (ops/s)"),
        ("mb_s", "Throughput (MB/s)"),
        ("p50_us", "p50 Latency (us)"),
        ("p99_us", "p99 Latency (us)")
    ]

    labels = {"base": "Baseline", "coord": "Coordinator"}

    for metric, ylabel in plots:
        for mode in ("read", "write", "mixed"):
            fig, ax = plt.subplots(figsize=(6, 4))
            plotted = False

            for arch in ("base", "coord"):
                data = sorted(
                    [r for r in results
                     if r["arch"] == arch and r["mode"] == mode],
                    key=lambda r: r["clients"]
                )

                if not data:
                    continue

                plotted = True

                ax.errorbar(
                    [r["clients"] for r in data],
                    [r[metric + "_mean"] for r in data],
                    yerr=[r[metric + "_sd"] for r in data],
                    marker="o",
                    capsize=4,
                    label=labels[arch]
                )

            if not plotted:
                plt.close(fig)
                continue

            ax.set_xscale("log", base=2)
            ticks = sorted({
                r["clients"] for r in results
                if r["mode"] == mode
            })
            ax.set_xticks(ticks)
            ax.set_xticklabels(ticks)
            ax.set_xlabel("Number of Concurrent Clients")
            ax.set_ylabel(ylabel)
            ax.set_title(mode.capitalize() + " Workload")
            ax.grid(True, alpha=0.3)
            ax.legend()

            fig.tight_layout()

            for ext in ("png", "pdf"):
                fig.savefig(
                    os.path.join(figures, f"{mode}_{metric}.{ext}"),
                    dpi=300,
                    bbox_inches="tight"
                )

            plt.close(fig)

    print(f"Summary saved to {summary}")
    print(f"Figures saved to {figures}")

    return True


def fault(run_dir):
    paths = sorted(glob.glob(os.path.join(run_dir, "fault_t*.csv")))
    if not paths:
        return False

    print("Fault runs (worker SIGKILLed mid-run)")
    mttrs = []
    for path in paths:
        name = os.path.basename(path)[:-4]
        try:
            with open(path[:-4] + ".kill") as f:
                kill_us = int(re.search(r"kill_us=(\d+)", f.read()).group(1))
        except (OSError, AttributeError):
            print(f"  {name}: no kill timestamp, skipped")
            continue

        rows = load(path)
        errors = sum(1 for r in rows if r[2] != 0)
        before = sorted(l for s, l, st in rows if st == 0 and s + l <= kill_us)
        after = sorted((s + l, l) for s, l, st in rows
                       if st == 0 and s + l > kill_us)[:2]
        if not before or not after:
            print(f"  {name}: no operations on both sides of the kill, skipped")
            continue

        med = pct(before, 50)
        end, l = max(after, key=lambda r: r[1])
        mttr = end - kill_us
        mttrs.append(mttr)
        try:
            with open(path[:-4] + "_server.log") as f:
                rec = RECOVERY_RE.search(f.read())
        except OSError:
            rec = None
        server = (f"{rec.group(1)} reply-cache hit(s), {rec.group(2)} "
                  "redispatched" if rec else
                  "no request had been sent to the killed worker")
        print(f"  {name}: MTTR {mttr / 1000:.2f} ms (stalled op {l} us = "
              f"{l / max(med, 1):.1f}x median {med} us; server: {server}; "
              f"failed ops {errors})")

    if mttrs:
        m, sd = mean_sd(mttrs)
        print(f"  MTTR over {len(mttrs)} trials: {m / 1000:.2f} +/- "
              f"{sd / 1000:.2f} ms")
    print()
    return True


def main():
    if len(sys.argv) > 2:
        sys.exit(__doc__)
    if len(sys.argv) == 2:
        run_dir = sys.argv[1]
    else:
        dirs = [d for d in glob.glob(os.path.join(TRIALS_ROOT, "*"))
                if os.path.isdir(d)]
        if not dirs:
            sys.exit(f"no run directories under {TRIALS_ROOT}")
        run_dir = max(dirs, key=os.path.getmtime)

    print(f"Run directory: {run_dir}\n")
    found = summarize(run_dir)
    found = fault(run_dir) or found
    if not found:
        sys.exit(f"no benchmark CSV files in {run_dir}")


if __name__ == "__main__":
    main()
