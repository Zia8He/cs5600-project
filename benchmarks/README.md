# OctoFS Benchmarks

Automated black-box benchmarks for the two OctoFS servers: the baseline
(`octofs baseline`, one shared thread pool) and the coordinator
(`octofs server`, worker processes with crash recovery). The scripts can be
started from any directory; they change to the repo root themselves.

## Files

| File | Purpose |
|---|---|
| `bench_client.c` | Closed-loop client on one TCP connection; one CSV row per operation |
| `common.sh` | Shared shell helpers: build, start/stop a server, run the client |
| `run_bench.sh` | No-fault runs: both servers x read/write/mixed x N trials |
| `run_fault.sh` | Fault runs: kills the coordinator worker serving the client, mid-run |
| `inject_fault.py` | Finds the busy worker (CPU time from `/proc`) and SIGKILLs it at a fixed time |
| `analyze.py` | Throughput, latency percentiles and MTTR for one run directory |
| `trials/` | Raw data; every script invocation gets its own subdirectory |

## Requirements

Linux (the fault injector reads `/proc`), gcc, make, Python 3.7 or newer.

The baseline must set `TCP_NODELAY` on client sockets, as the coordinator
does. Without it, every baseline reply waits about 40 ms for a delayed ACK
(Nagle's algorithm), and a 20000-operation baseline trial takes about
15 minutes.

## Usage

```bash
bash benchmarks/run_bench.sh [TRIALS] [OPS]   # default: 5 trials x 20000 ops
bash benchmarks/run_fault.sh [TRIALS]         # default: 5 trials
python3 benchmarks/analyze.py [RUN_DIR]       # default: most recent run
```

Running the client by hand against a server on port 9000:

```bash
benchmarks/bench_client -m setup -f 64 127.0.0.1 9000
benchmarks/bench_client -m mixed -n 20000 -f 64 127.0.0.1 9000 > out.csv
```

Client options: `-m setup|read|write|mixed`, `-f` number of files,
`-s` bytes per operation (1 to 4096), `-n` number of operations,
`-d` run for a number of seconds instead.

## Workloads

- `setup` creates `f_0 .. f_<F-1>` and writes the given number of bytes to
  each (not timed). Run it with the same `-f` as the measured run.
- `read` and `write` use offset 0 and cycle through the files.
- `mixed` alternates write and read.

## Method

- Every trial uses a fresh 32 MB image and a fresh server process.
- Baseline and coordinator trials are interleaved, so drift in the VM
  affects both.
- One client, so each server uses one worker (process or thread).
  Concurrent clients are not implemented yet.
- Fault runs use 2 coordinator workers. The client runs a mixed workload
  for 3 s and the worker serving it is killed with SIGKILL at 1.5 s.
- Servers are stopped with SIGTERM, then SIGKILL after 1 s.

## Metrics

| Metric | How it is computed |
|---|---|
| Throughput | successful ops / (last completion - first start) per trial; mean +/- stdev across trials |
| Latency | per-operation round trip seen by the client (CLOCK_MONOTONIC); mean, p50, p95, p99 (nearest rank) and max over all trials |
| MTTR | completion time of the stalled operation - kill time; the stalled operation is the slower of the first two operations completing after the kill |

## Raw data

- `trials/bench_<time>/`: `<arch>_<mode>_t<N>.csv`, `.log` (client summary),
  `_server.log`
- `trials/fault_<time>/`: `fault_t<N>.csv`, `.log`, `.kill` (kill time,
  worker, pid), `_server.log`

CSV columns: `op,type,start_us,latency_us,status`. `start_us` is wall-clock
time (CLOCK_REALTIME) so it can be compared with the kill time.
