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
| `run_fault_baseline.sh` | Fault runs for the baseline: SIGKILL, supervisor restart, client reconnect |
| `run_hang.sh` | Hang runs: a coordinator worker stops responding; the watchdog recovers it |
| `inject_fault.py` | Finds the busy worker (CPU time from `/proc`) and SIGKILLs it at a fixed time |
| `analyze.py` | Throughput, latency percentiles and MTTR for one run directory |
| `make_figures.py` | Paper figures (fault timeline, clients served, concurrency) from the raw CSVs |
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
`-d` run for a number of seconds instead, `-r` reconnect and retry after a
lost connection (baseline fault runs).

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


## Single-Client Benchmark (Tables I and II)

    python3 benchmarks/analyze.py benchmarks/trials/bench_20261130-122754

- 5 trials x 3 workloads x 2 architectures, one client, 20,000 operations
  per trial.
- Latency percentiles pool the operations of all five trials (nearest
  rank); throughput is mean +/- sample standard deviation across trials.
- Output: trials/results/bench_analysis.txt
- This run was recorded with an earlier version of run_bench.sh, whose file
  names have no `_c1`. `bash benchmarks/run_bench.sh 5 20000 1` repeats it
  with the current script; analyze.py reads both name formats.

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

## Machines

The runs come from two VMs. Within every run, baseline and coordinator
trials ran on the same VM, so the two architectures are compared only
within a run, never across runs.

| Run | VM | Used for |
|---|---|---|
| bench_20261130-122754 | A&nbsp;(Zijuan) | Single-client throughput and latency (Tables I and II) |
| fault_20261130-122915 | A&nbsp;(Zijuan) | Coordinator MTTR, first measurement (Table IV, Fig. 3) |
| fault_base_20261212-162428 |A&nbsp;(Zijuan) | Baseline MTTR (Table IV) |
| fault_20261212-162444 | A&nbsp;(Zijuan) | Coordinator MTTR, repeated right after the baseline run (Table IV)|
| hang_20261212-162500 | A&nbsp;(Zijuan) | Hang recovery (Section V-F)|
| bench_20261130-122654, fault_20261130-122702 | A&nbsp;(Zijuan) | Trial runs, not used in the paper |
| bench_20261130-122750 | B&nbsp;(Xinyi) | Concurrency (Table III, Figs. 1 and 2) |
| integrity_20261130-123749 | B&nbsp;(Xinyi) | Concurrent write integrity (Section V-D)|

Directory names use each VM's local time zone (A: UTC-8, B: UTC-5), so
names from different VMs cannot be compared with each other. For the same
server and workload, the one-client throughput of bench_20261130-122754
(VM A) and of the one-client configurations in bench_20261130-122750
(VM B) differ by 1.2 to 1.6x.

## Evaluation Environment

| Spec | VM A (Zijuan) | VM B (Xinyi) |
|---|---|---|
| Architecture | ARM64 (aarch64) | ARM64 (aarch64) |
| CPU | Apple, 6 virtual CPUs | Apple, 4 virtual CPUs |
| Memory | 7.7 GiB | 7.7 GiB |
| OS | Ubuntu 24.04.5 LTS | Ubuntu 24.04.5 LTS |
| Kernel | 7.0.0-44-generic | 7.0.0-43-generic |

On both VMs, client and server run on the same VM over loopback TCP, with
a 32 MiB filesystem image, 4096-byte operations and 64 shared files.
Server workers: 4 in the no-fault runs, 2 in the fault and hang runs.

## Fault Injection and MTTR

    bash benchmarks/run_fault.sh 5
    python3 benchmarks/analyze.py benchmarks/trials/fault_20261130-122915

- 5 trials, mixed workload, 2 coordinator workers.
- Worker SIGKILL at 1.5 s into a 3 s run via inject_fault.py.
- MTTR: 0.83 +/- 0.38 ms (sub-millisecond recovery).
- All 5 trials: 0 failed operations, 1 request redispatched per trial.
- For the baseline under the same fault, see the next section.

## Deterministic Crash Tests

    OCTOFS_FAULT=crash_after_write ./octofs server <image> <port> 2
    OCTOFS_FAULT=crash_after_create ./octofs server <image> <port> 2

- crash_after_write: worker killed after pwrite() but before reply.
  Coordinator returns cached reply (1 DRC hit). Data verified correct.
- crash_after_create: worker killed after file creation but before reply.
  Coordinator recovers via LOOKUP fallback. File created exactly once.
  
## Baseline Fault Injection and MTTR

    bash benchmarks/run_fault_baseline.sh 5
    python3 benchmarks/analyze.py benchmarks/trials/fault_base_20261212-162428
    bash benchmarks/run_fault.sh 5
    python3 benchmarks/analyze.py benchmarks/trials/fault_20261212-162444

- Same workload, kill time and MTTR definition as the coordinator fault
  runs: mixed, 3 s, SIGKILL at 1.5 s, 2 threads, one client.
- A thread cannot be killed alone: SIGKILL sent to any thread, or a fatal
  signal such as SIGSEGV raised in one, ends the whole process. The fault
  is therefore a SIGKILL of the baseline process.
- A supervisor loop restarts the baseline at once and keeps the image, so
  the MTTR is a lower bound for a real process manager.
- `bench_client -r` reconnects and retries the interrupted operation. File
  handles stay valid across the restart because the protocol is stateless.
- The coordinator fault run was repeated right after the baseline run, on
  the same VM, so the two can be compared directly.

| Run | MTTR (5 trials) | Range | Failed ops | Per trial |
|---|---|---|---|---|
| Baseline, fault_base_20261212-162428 | 3.31 +/- 0.34 ms | 3.09 to 3.91 ms | 0 | 1 restart, 1 client reconnect |
| Coordinator, fault_20261212-162444 | 0.96 +/- 0.33 ms | 0.72 to 1.53 ms | 0 | 1 request redispatched |

## Hang Recovery

    bash benchmarks/run_hang.sh 5

- Coordinator with 2 workers and `OCTOFS_FAULT=hang_on_read`: the worker
  serving the client stops responding, but stays alive, at its first READ
  1.5 s after it started.
- The watchdog (checked every 100 ms, 2 s timeout) kills it, and the READ
  is redispatched to the respawned worker.
- Results (hang_20261212-162500): in all 5 trials the watchdog killed the
  worker 2029 to 2065 ms after its oldest request was sent, the slowest
  client operation took 2033.0 to 2068.9 ms, 1 request was redispatched,
  and no operation failed.
- Per-trial summary in `trials/hang_20261212-162500/summary.txt`.

## Submitted Raw Data and Results

- Raw single-client data: benchmarks/trials/bench_20261130-122754/
- Raw benchmark data: benchmarks/trials/bench_20261130-122750/
- Raw baseline fault data: benchmarks/trials/fault_base_20261212-162428/
- Raw coordinator fault data, repeat: benchmarks/trials/fault_20261212-162444/
- Raw hang data: benchmarks/trials/hang_20261212-162500/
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

    python3 benchmarks/analyze.py benchmarks/trials/bench_20261130-122754
    python3 benchmarks/analyze.py benchmarks/trials/bench_20261130-122750
    python3 benchmarks/analyze.py benchmarks/trials/fault_20261130-122915
    python3 benchmarks/analyze.py benchmarks/trials/fault_base_20261212-162428
    python3 benchmarks/analyze.py benchmarks/trials/fault_20261212-162444
    cat benchmarks/trials/hang_20261212-162500/summary.txt
