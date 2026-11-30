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
        m = re.match(r"(base|coord)_(read|write|mixed)_t\d+\.csv$",
                     os.path.basename(path))
        if m:
            groups.setdefault((m.group(1), m.group(2)), []).append(path)
    if not groups:
        return False

    print("No-fault runs (latency in us, nearest-rank percentiles)")
    print(f"{'arch':<12}{'mode':<7}{'trials':>6}  {'ops/s mean +/- sd':<20}"
          f"{'mean':>7}{'p50':>7}{'p95':>7}{'p99':>7}{'max':>8}")
    names = {"base": "baseline", "coord": "coordinator"}
    for arch in ("base", "coord"):
        for mode in ("read", "write", "mixed"):
            paths = sorted(groups.get((arch, mode), []))
            if not paths:
                continue
            lats, tputs, errors = [], [], 0
            for p in paths:
                rows = load(p)
                ok = [r for r in rows if r[2] == 0]
                errors += len(rows) - len(ok)
                if len(ok) < 2:
                    continue
                span = max(s + l for s, l, _ in ok) - min(s for s, _, _ in ok)
                tputs.append(len(ok) / (span / 1e6))
                lats.extend(l for _, l, _ in ok)
            if not lats:
                print(f"{names[arch]:<12}{mode:<7} no successful operations")
                continue
            lats.sort()
            m, sd = mean_sd(tputs)
            tput = f"{m:.0f} +/- {sd:.0f}"
            print(f"{names[arch]:<12}{mode:<7}{len(paths):>6}  {tput:<20}"
                  f"{statistics.mean(lats):>7.0f}{pct(lats, 50):>7}"
                  f"{pct(lats, 95):>7}{pct(lats, 99):>7}{lats[-1]:>8}"
                  + (f"  ({errors} failed ops excluded)" if errors else ""))
    print()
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
