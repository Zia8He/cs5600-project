#!/usr/bin/env python3
"""
analyze.py — Compute statistics from OctoFS benchmark CSV files.

Reads benchmarks/trials/*.csv and prints summary tables.
Optionally computes MTTR from fault-injection trials.

Usage:
    python3 benchmarks/analyze.py           # normal benchmarks
    python3 benchmarks/analyze.py --fault   # fault injection analysis
    python3 benchmarks/analyze.py --all     # both
"""

import csv
import glob
import os
import statistics
import sys

TRIAL_DIR = "benchmarks/trials"


def load_csv(path):
    """Return list of (op_num, op_type, latency_us, status) tuples."""
    rows = []
    with open(path) as f:
        reader = csv.DictReader(f)
        for r in reader:
            rows.append((
                int(r["op_num"]),
                r["op_type"],
                int(r["latency_us"]),
                int(r["status"]),
            ))
    return rows


def percentile(data, p):
    """Simple percentile (nearest-rank)."""
    if not data:
        return 0
    s = sorted(data)
    k = int(len(s) * p / 100)
    return s[min(k, len(s) - 1)]


def summarize_trials(pattern, label):
    """Aggregate latency stats across matching trial files."""
    files = sorted(glob.glob(os.path.join(TRIAL_DIR, pattern)))
    if not files:
        return

    all_latencies = []
    per_trial_ops_sec = []

    for path in files:
        rows = load_csv(path)
        lats = [r[2] for r in rows if r[3] == 0]  # only successful ops
        all_latencies.extend(lats)

        # Read the companion .log for ops/sec
        log = path.replace(".csv", ".log")
        if os.path.exists(log):
            with open(log) as f:
                for line in f:
                    if "ops/sec" in line:
                        # e.g. "bench: 1000 ops in 0.345 s = 2898.6 ops/sec"
                        parts = line.split("=")
                        if len(parts) >= 2:
                            try:
                                ops = float(parts[1].split()[0])
                                per_trial_ops_sec.append(ops)
                            except (ValueError, IndexError):
                                pass

    if not all_latencies:
        print(f"  {label}: no successful operations")
        return

    n = len(all_latencies)
    mean = statistics.mean(all_latencies)
    p50 = percentile(all_latencies, 50)
    p95 = percentile(all_latencies, 95)
    p99 = percentile(all_latencies, 99)
    mn = min(all_latencies)
    mx = max(all_latencies)

    throughput_str = ""
    if per_trial_ops_sec:
        t_mean = statistics.mean(per_trial_ops_sec)
        t_std = statistics.stdev(per_trial_ops_sec) if len(per_trial_ops_sec) > 1 else 0
        throughput_str = f"  throughput: {t_mean:.1f} +/- {t_std:.1f} ops/sec"

    print(f"  {label} ({len(files)} trials, {n} ops total):")
    print(f"    mean={mean:.0f} us  p50={p50} us  p95={p95} us  "
          f"p99={p99} us  min={mn} us  max={mx} us")
    if throughput_str:
        print(throughput_str)


def analyze_fault():
    """Compute MTTR from fault injection trials."""
    files = sorted(glob.glob(os.path.join(TRIAL_DIR, "fault_mixed_t*.csv")))
    if not files:
        print("No fault injection trials found.")
        return

    print("\n=== Fault Injection (MTTR) ===\n")

    mttrs = []
    for path in files:
        rows = load_csv(path)
        # Find latency spike: the request that took much longer than
        # its neighbors is the one that hit the crash+recovery path.
        lats = [r[2] for r in rows if r[3] == 0]
        if len(lats) < 10:
            print(f"  {os.path.basename(path)}: too few ops")
            continue

        # Median of first half as the "normal" baseline
        half = len(lats) // 2
        normal_median = percentile(lats[:half], 50)
        threshold = max(normal_median * 5, 1000)  # at least 1ms spike

        # Find the first op above threshold (the recovery op)
        spike_idx = None
        for i, lat in enumerate(lats):
            if lat > threshold:
                spike_idx = i
                break

        if spike_idx is None:
            print(f"  {os.path.basename(path)}: no spike detected "
                  f"(threshold={threshold} us)")
            continue

        mttr_us = lats[spike_idx]
        mttrs.append(mttr_us)
        print(f"  {os.path.basename(path)}: "
              f"spike at op {spike_idx}, MTTR ~{mttr_us} us "
              f"({mttr_us/1000:.1f} ms)")

    if mttrs:
        mean = statistics.mean(mttrs)
        print(f"\n  Mean MTTR: {mean:.0f} us ({mean/1000:.1f} ms)")
        if len(mttrs) > 1:
            sd = statistics.stdev(mttrs)
            print(f"  Stdev:     {sd:.0f} us ({sd/1000:.1f} ms)")


def main():
    do_fault = "--fault" in sys.argv or "--all" in sys.argv
    do_normal = "--fault" not in sys.argv or "--all" in sys.argv

    if do_normal:
        print("=== Coordinator ===\n")
        for mode in ["read", "write", "mixed"]:
            summarize_trials(f"coord_{mode}_t*.csv", mode)
        print()

        print("=== Baseline ===\n")
        for mode in ["read", "write", "mixed"]:
            summarize_trials(f"base_{mode}_t*.csv", mode)
        print()

    if do_fault:
        analyze_fault()


if __name__ == "__main__":
    main()
