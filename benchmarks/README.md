# OctoFS Benchmarks

## Overview

This directory contains the automated benchmarking rig for comparing the OctoFS coordinator (process-per-worker with fault recovery) against the baseline (shared thread pool).

## Files

| File | Purpose |
|------|---------|
| `bench_client.c` | C benchmark client. Sends batches of read/write/mixed operations and records per-request latency as CSV. |
| `run_bench.sh` | Main benchmark script. Starts servers, runs multiple trials for both architectures, collects raw data. |
| `run_fault.sh` | Fault injection benchmark. Measures MTTR by crashing a worker mid-stream. |
| `analyze.py` | Reads CSV trial data, computes mean, p50, p95, p99 latency, throughput, and MTTR. |
| `trials/` | Raw CSV and log output from benchmark runs. |

## Quick Start

From the repo root:

```bash
# Build everything (including the bench client)
make
gcc -O2 -Wall -Wextra -Isrc -o benchmarks/bench_client benchmarks/bench_client.c

# Run the full benchmark suite (5 trials x 1000 ops, both architectures)
bash benchmarks/run_bench.sh

# Run fault injection trials
bash benchmarks/run_fault.sh

# Analyze results
python3 benchmarks/analyze.py --all
```

## Configuration

Edit the variables at the top of each script:

- `TRIALS` — number of trials per configuration (default: 5)
- `OPS` — operations per trial (default: 1000)
- `DATA_SIZE` — bytes per read/write (default: 4096)
- `NUM_WORKERS` — worker count for both architectures (default: 4)
- `IMG_BLOCKS` — disk image size in blocks (default: 8192 = 32 MB)

## Metrics

| Metric | Definition | Source |
|--------|-----------|--------|
| Throughput | Operations per second | bench_client stderr summary |
| Mean latency | Average request round-trip time | Per-request CSV timestamps |
| p50 / p95 / p99 | Latency percentiles | Per-request CSV timestamps |
| MTTR | Time of the recovery request (spike) during fault injection | Per-request CSV + threshold detection |

## Workload Modes

- **setup** — Creates N files with initial data. Run once before read/mixed benchmarks.
- **read** — Sequential reads of existing files.
- **write** — Sequential writes (overwrite at offset 0).
- **mixed** — Alternating read/write operations.

## Methodology

- Each trial uses a fresh disk image to avoid caching artifacts.
- Server is started and stopped per trial.
- The benchmark client resolves file handles during setup (not measured).
- Only successful operations (status=0) are included in latency statistics.
- Environment: single Linux VM. Document CPU, memory, and kernel version when reporting.

## Raw Data Format

Each CSV file has columns: `op_num,op_type,latency_us,status`

```
op_num,op_type,latency_us,status
0,write,245,0
1,read,89,0
...
```
