#!/bin/bash
#
# run_fault.sh — Fault injection benchmark for MTTR measurement
#
# Measures how long the coordinator takes to recover from a worker
# crash, by sending a steady stream of requests and killing a worker
# mid-stream.  MTTR is defined as the gap between the last successful
# response before the fault and the first successful response after.
#
# Usage: ./benchmarks/run_fault.sh [num_trials]
#
# The coordinator must be built with OCTOFS_FAULT support in the
# worker (already present in coordinator.c).

set -euo pipefail

TRIALS=${1:-5}
OPS=500
DATA_SIZE=4096
NUM_FILES=32
NUM_WORKERS=2
IMG_BLOCKS=8192
HOST=127.0.0.1
PORT=9300

TRIAL_DIR="benchmarks/trials"
mkdir -p "$TRIAL_DIR"

wait_for_port() {
    for i in $(seq 1 30); do
        if nc -z "$HOST" "$1" 2>/dev/null; then return 0; fi
        sleep 0.1
    done
    echo "ERROR: port $1 did not open" >&2; return 1
}

SERVER_PID=0
cleanup() {
    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
    rm -f /tmp/bench_fault.img
}
trap cleanup EXIT

echo "=== Building ==="
make -s
[ -f benchmarks/bench_client ] || \
    gcc -O2 -Wall -Wextra -Isrc -o benchmarks/bench_client \
        benchmarks/bench_client.c

echo ""
echo "=== Fault injection: $TRIALS trials x $OPS ops ==="

for t in $(seq 1 "$TRIALS"); do
    rm -f /tmp/bench_fault.img
    ./octofs mkfs /tmp/bench_fault.img $IMG_BLOCKS 2>/dev/null

    # crash_after_write: the first WRITE that completes kills the worker
    # before it replies.  The flag is one-shot (fault_fired in shared mem).
    OCTOFS_FAULT=crash_after_write \
        ./octofs server /tmp/bench_fault.img $PORT $NUM_WORKERS \
        2>"$TRIAL_DIR/fault_server_t${t}.log" &
    SERVER_PID=$!
    wait_for_port $PORT

    benchmarks/bench_client $HOST $PORT setup $NUM_FILES $DATA_SIZE \
        2>/dev/null

    # mixed workload so the fault fires on a write
    OUT="$TRIAL_DIR/fault_mixed_t${t}.csv"
    benchmarks/bench_client $HOST $PORT mixed $OPS $DATA_SIZE \
        > "$OUT" 2>"$TRIAL_DIR/fault_mixed_t${t}.log"

    echo "  trial $t: $(tail -1 "$TRIAL_DIR/fault_mixed_t${t}.log")"
    echo "    server: $(grep -E 'recovery|cache_hit|crash' \
        "$TRIAL_DIR/fault_server_t${t}.log" | tail -3)"

    kill "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
    SERVER_PID=0
    sleep 0.2
done

echo ""
echo "=== Done.  Analyze MTTR with: python3 benchmarks/analyze.py --fault ==="
