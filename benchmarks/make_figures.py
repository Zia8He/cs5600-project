#!/usr/bin/env python3
"""Paper figures built from the raw trial CSVs in the OctoFS repo.

usage: python3 make_figures.py <repo>/benchmarks/trials

Writes fault_timeline.pdf and active_clients.pdf to the current directory.
"""
import csv
import glob
import os
import sys

import matplotlib
matplotlib.use("Agg")
import matplotlib.pyplot as plt

BASE = "#257de0"    # baseline (blue), same role as the existing figures
COORD = "#f47230"   # coordinator (orange)
INK = "#191919"
INK2 = "#666666"
GRID = "#e5e5e5"

plt.rcParams.update({
    "font.family": "serif",
    "font.size": 8,
    "axes.edgecolor": INK2,
    "axes.labelcolor": INK,
    "xtick.color": INK2,
    "ytick.color": INK2,
    "axes.spines.top": False,
    "axes.spines.right": False,
    "pdf.fonttype": 42,
})

trials = sys.argv[1]
FAULT = os.path.join(trials, "fault_20261130-122915")
BENCH = os.path.join(trials, "bench_20261130-122750")
OPS_PER_CLIENT = 20000


def rows(path):
    with open(path) as f:
        r = csv.reader(f)
        next(r)
        return [(int(a[2]), int(a[3]), int(a[4])) for a in r]


# ---- Figure: client-observed latency around the worker kill ----------------
fig, ax = plt.subplots(figsize=(3.4, 1.55))
for i, path in enumerate(sorted(glob.glob(os.path.join(FAULT, "fault_t*.csv")))):
    kill_us = int(open(path[:-4] + ".kill").read().split()[0].split("=")[1])
    data = rows(path)
    xs = [(s + lat - kill_us) / 1000.0 for s, lat, _ in data]   # completion, ms
    ys = [lat for _, lat, _ in data]
    win = [(x, y) for x, y in zip(xs, ys) if -15 <= x <= 15]
    ax.scatter([x for x, _ in win], [y for _, y in win], s=3, color=COORD,
               alpha=0.35, linewidths=0, label="Coordinator ops" if i == 0 else None)
    # the stalled op: the slower of the first two ops that complete after the kill
    after = sorted([(x, y) for x, y in zip(xs, ys) if x >= 0])[:2]
    sx, sy = max(after, key=lambda p: p[1])
    ax.scatter([sx], [sy], s=22, color=COORD, edgecolors="white",
               linewidths=1.2, zorder=3, label="Stalled op" if i == 0 else None)
ax.axvline(0, color=INK2, lw=1, ls="--")
ax.text(0.4, 2500, "SIGKILL", color=INK2, fontsize=7, va="center")
ax.set_yscale("log")
ax.set_ylim(80, 4000)
ax.set_xlim(-15, 15)
ax.set_xlabel("Time relative to worker kill (ms)")
ax.set_ylabel("Request latency ($\\mu$s)")
ax.grid(True, axis="y", color=GRID, lw=0.6)
ax.legend(loc="upper left", frameon=False, fontsize=7, handletextpad=0.2)
fig.tight_layout(pad=0.3)
fig.savefig("fault_timeline.pdf")
plt.close(fig)


# ---- Figure: clients being served over time, 16 clients --------------------
def active_series(path):
    data = rows(path)
    wins = []
    for i in range(0, len(data), OPS_PER_CLIENT):
        chunk = data[i:i + OPS_PER_CLIENT]
        wins.append((min(s for s, _, _ in chunk),
                     max(s + lat for s, lat, _ in chunk)))
    t0 = min(s for s, _ in wins)
    ev = sorted([(s, 1) for s, _ in wins] + [(e, -1) for _, e in wins])
    xs, ys, c = [0.0], [0], 0
    for t, d in ev:
        c += d
        xs.append((t - t0) / 1e6)
        ys.append(c)
    return xs, ys


fig, ax = plt.subplots(figsize=(3.4, 1.4))
for arch, color, name in (("base", BASE, "Baseline"), ("coord", COORD, "Coordinator")):
    xs, ys = active_series(os.path.join(BENCH, f"{arch}_write_c16_t1.csv"))
    ax.step(xs, ys, where="post", color=color, lw=1.6)
    ax.text(0.45, 4.6 if arch == "base" else 13.8, name,
            color=INK, fontsize=7, va="bottom")
ax.set_ylim(0, 17)
ax.set_yticks([0, 4, 8, 12, 16])
ax.set_xlim(0, 2.75)
ax.set_xlabel("Time since first request (s)")
ax.set_ylabel("Clients served")
ax.grid(True, axis="y", color=GRID, lw=0.6)
fig.tight_layout(pad=0.3)
fig.savefig("active_clients.pdf")
plt.close(fig)
print("wrote fault_timeline.pdf active_clients.pdf")


# ---- Figure: throughput and p99 vs clients, all workloads -------------------
summary = os.path.join(os.path.dirname(os.path.abspath(trials)), "results",
                       "concurrency", "summary.csv")
with open(summary) as f:
    srows = list(csv.DictReader(f))

fig, axes = plt.subplots(2, 3, figsize=(7.0, 3.3), sharex=True)
for col, mode in enumerate(("read", "write", "mixed")):
    for row, (metric, scale, ylabel) in enumerate((
            ("ops_s", 1000.0, "Throughput (K ops/s)"),
            ("p99_us", 1.0, "p99 latency ($\\mu$s)"))):
        ax = axes[row][col]
        for arch, color, name in (("base", BASE, "Baseline"),
                                  ("coord", COORD, "Coordinator")):
            d = sorted((r for r in srows if r["arch"] == arch and r["mode"] == mode),
                       key=lambda r: int(r["clients"]))
            x = [int(r["clients"]) for r in d]
            y = [float(r[metric + "_mean"]) / scale for r in d]
            e = [float(r[metric + "_sd"]) / scale for r in d]
            ax.errorbar(x, y, yerr=e, color=color, lw=1.6, marker="o", ms=3.5,
                        capsize=2, elinewidth=0.8, label=name)
        ax.set_xscale("log", base=2)
        ax.set_xticks([1, 2, 4, 8, 16])
        ax.set_xticklabels(["1", "2", "4", "8", "16"])
        ax.set_ylim(bottom=0)
        ax.grid(True, axis="y", color=GRID, lw=0.6)
        if row == 0:
            ax.set_title(mode.capitalize(), fontsize=8, color=INK)
        else:
            ax.set_xlabel("Concurrent clients")
        if col == 0:
            ax.set_ylabel(ylabel)
axes[0][0].legend(loc="center left", bbox_to_anchor=(0.0, 0.58), frameon=False, fontsize=7)
fig.tight_layout(pad=0.3, h_pad=0.6, w_pad=0.8)
fig.savefig("concurrency.pdf")
plt.close(fig)
print("wrote concurrency.pdf")
