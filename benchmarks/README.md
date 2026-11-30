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
| `run_bench.sh` | No-fault runs: both servers x workloads x client counts x trials |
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
bash benchmarks/run_bench.sh [TRIALS] [OPS] [CLIENT_COUNTS]   # default: 5 trials x 20000 ops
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
- Concurrent client counts: 1, 2, 4, 8, and 16.
- Both architectures use four workers.
- Each client uses an independent TCP connection.
- Fault runs use 2 coordinator workers. The client runs a mixed workload
  for 3 s and the worker serving it is killed with SIGKILL at 1.5 s.
- Servers are stopped with SIGTERM, then SIGKILL after 1 s.

## Metrics

| Metric | How it is computed |
|---|---|
| Throughput | successful ops / (last completion - first start) per trial; mean +/- stdev across trials |
| Latency | per-operation round trip seen by the client (CLOCK_MONOTONIC); Per-trial latency statistics with mean and sample standard deviation across trials |
| MTTR | completion time of the stalled operation - kill time; the stalled operation is the slower of the first two operations completing after the kill |

## Raw data

- `trials/bench_<time>/`: `<arch>_<mode>_c<clients>_t<trial>.csv`, `.log` (client summary),
  `_server.log`
- `trials/fault_<time>/`: `fault_t<N>.csv`, `.log`, `.kill` (kill time,
  worker, pid), `_server.log`

CSV columns: `op,type,start_us,latency_us,status`. `start_us` is wall-clock
time (CLOCK_REALTIME) so it can be compared with the kill time.


## Concurrent Benchmark

    bash benchmarks/run_bench.sh 5 20000 "1 2 4 8 16"
    python3 benchmarks/analyze.py [RUN_DIR]

- 150 trials and 18,600,000 operations.
- Metrics: ops/s, MB/s, p50 and p99 latency.
- Mean and sample standard deviation across five trials.
- Aggregate throughput uses the elapsed time across all clients.
- MB/s uses decimal megabytes and 4096 bytes per operation.
- Generates summary.csv and 12 figures under benchmarks/results/<run-name>/.
- Matplotlib is required for figure generation.

## Concurrent Write Integrity

    bash benchmarks/run_integrity.sh

- Tests both architectures with 1, 2, 4, 8, and 16 clients.
- Uses distinct client-specific byte patterns.
- Verifies independent-file and shared-file writes.
- All 10 configurations passed.
- 12,400 writes and 12,400 immediate read checks.
- 72 final read checks.
- No data corruption detected in the tested scenarios.

## Evaluation Environment

- Architecture: ARM64 (aarch64)
- CPU: Apple, 4 virtual CPUs
- Memory: 7.7 GiB
- OS: Ubuntu 24.04.5 LTS
- Kernel: 7.0.0-43-generic
- Server workers: 4
- Filesystem image: 32 MiB
- Operation size: 4096 bytes
- Shared files: 64

## Fault Injection and MTTR

    bash benchmarks/run_fault.sh 5
    python3 benchmarks/analyze.py benchmarks/trials/fault_20261130-122915

- 5 trials, mixed workload, 2 coordinator workers.
- Worker SIGKILL at 1.5 s into a 3 s run via inject_fault.py.
- MTTR: 0.83 +/- 0.38 ms (sub-millisecond recovery).
- All 5 trials: 0 failed operations, 1 request redispatched per trial.
- Baseline has no equivalent: a thread crash terminates the entire process.

## Deterministic Crash Tests

    OCTOFS_FAULT=crash_after_write ./octofs server <image> <port> 2
    OCTOFS_FAULT=crash_after_create ./octofs server <image> <port> 2

- crash_after_write: worker killed after pwrite() but before reply.
  Coordinator returns cached reply (1 DRC hit). Data verified correct.
- crash_after_create: worker killed after file creation but before reply.
  Coordinator recovers via LOOKUP fallback. File created exactly once.
  
## Submitted Raw Data and Results

- Raw benchmark data: benchmarks/trials/bench_20261130-122750/
- Raw integrity logs: benchmarks/trials/integrity_20261130-123749/
- Published summaries and figures: benchmarks/results/concurrency/
- Raw fault data: benchmarks/trials/fault_20261130-122915/
- Fault analysis: benchmarks/trials/results/fault_analysis.txt
  
The submitted raw data includes 150 uncompressed trial CSV files
containing 18,600,000 individual request records.

Each aggregate trial CSV preserves all measured requests from all
clients. Duplicate per-client CSV files are retained locally.

All benchmark scripts write raw data under benchmarks/trials/.
Generated summaries and figures are stored under benchmarks/results/.

To reproduce the analysis:

    python3 benchmarks/analyze.py benchmarks/trials/bench_20261130-122750
    python3 benchmarks/analyze.py benchmarks/trials/fault_20261130-122915
