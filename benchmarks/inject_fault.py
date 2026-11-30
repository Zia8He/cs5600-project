#!/usr/bin/env python3
"""
inject_fault.py: SIGKILL the OctoFS worker that is serving the client.

Usage: inject_fault.py <coordinator_log> <kill_at_seconds>

Reads the worker PIDs from the coordinator's log ("worker N started
(pid P)"), waits until kill_at_seconds after this script started, picks
the worker that used the most CPU time in the last 0.5 s (the one serving
the client), and kills it.  Prints one line:

    kill_us=<wall-clock microseconds> worker=<N> pid=<P>

kill_us uses the same clock (CLOCK_REALTIME) as bench_client's start_us.
"""

import os
import re
import signal
import sys
import time

SAMPLE_S = 0.5


def worker_pids(log_path):
    pids = {}
    with open(log_path) as f:
        for line in f:
            m = re.search(r"worker (\d+) started \(pid (\d+)\)", line)
            if m:
                pids[int(m.group(1))] = int(m.group(2))
    return pids


def cpu_ticks(pid):
    """utime + stime of a process in clock ticks, from /proc/<pid>/stat."""
    with open(f"/proc/{pid}/stat") as f:
        fields = f.read().rsplit(")", 1)[1].split()
    return int(fields[11]) + int(fields[12])    # stat fields 14 and 15


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    start = time.monotonic()
    log_path, kill_at = sys.argv[1], float(sys.argv[2])

    pids = worker_pids(log_path)
    if not pids:
        sys.exit(f"inject_fault: no worker PIDs in {log_path}")

    time.sleep(max(0.0, kill_at - SAMPLE_S - (time.monotonic() - start)))
    before = {w: cpu_ticks(p) for w, p in pids.items()}
    time.sleep(SAMPLE_S)
    busy = {w: cpu_ticks(p) - before[w] for w, p in pids.items()}
    victim = max(busy, key=busy.get)
    if busy[victim] == 0:
        sys.exit("inject_fault: no worker used CPU; is the client running?")

    kill_us = time.time_ns() // 1000
    os.kill(pids[victim], signal.SIGKILL)
    print(f"kill_us={kill_us} worker={victim} pid={pids[victim]}")


if __name__ == "__main__":
    main()
