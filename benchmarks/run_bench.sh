#!/bin/bash
#
# run_bench.sh — Automated benchmark for OctoFS coordinator vs baseline
#
# Usage: ./benchmarks/run_bench.sh [num_trials] [num_ops]
#
# Runs from the repo root.  Produces CSV files in benchmarks/trials/.

set -euo pipefail

TRIALS=${1:-5}
OPS=${2:-1000}
DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=4
IMG_BLOCKS=8192        # 32 MB image — fits the working set in cache
HOST=127.0.0.1

PORT_COORD=9100
PORT_BASE=9200

TRIAL_DIR="benchmarks/trials"
mkdir -p "$TRIAL_DIR"

# ---- helpers -----------------------------------------------------

wait_for_port() {
    local port=$1
    for i in $(seq 1 30); do
        if nc -z "$HOST" "$port" 2>/dev/null; then return 0; fi
        sleep 0.1
    done
    echo "ERROR: port $port did not open" >&2
    return 1
}

cleanup() {
    # Kill any background servers we started
    kill "$COORD_PID" 2>/dev/null || true
    kill "$BASE_PID" 2>/dev/null || true
    wait "$COORD_PID" 2>/dev/null || true
    wait "$BASE_PID" 2>/dev/null || true
    rm -f /tmp/bench_coord.img /tmp/bench_base.img
}
trap cleanup EXIT

COORD_PID=0
BASE_PID=0

# ---- build -------------------------------------------------------

echo "=== Building ==="
make -s

if [ ! -f benchmarks/bench_client ]; then
    gcc -O2 -Wall -Wextra -Isrc -o benchmarks/bench_client \
        benchmarks/bench_client.c
fi

# ---- coordinator benchmark ---------------------------------------

echo ""
echo "=== Coordinator (OctoFS): $TRIALS trials x $OPS ops ==="

for mode in read write mixed; do
    for t in $(seq 1 "$TRIALS"); do
        # Fresh image each trial
        rm -f /tmp/bench_coord.img
        ./octofs mkfs /tmp/bench_coord.img $IMG_BLOCKS 2>/dev/null

        ./octofs server /tmp/bench_coord.img $PORT_COORD $NUM_WORKERS \
            >/dev/null 2>&1 &
        COORD_PID=$!
        wait_for_port $PORT_COORD

        # Setup files
        benchmarks/bench_client $HOST $PORT_COORD setup $NUM_FILES \
            $DATA_SIZE 2>/dev/null

        # Run benchmark
        OUT="$TRIAL_DIR/coord_${mode}_t${t}.csv"
        benchmarks/bench_client $HOST $PORT_COORD "$mode" $OPS \
            $DATA_SIZE > "$OUT" 2>"$TRIAL_DIR/coord_${mode}_t${t}.log"

        echo "  $mode trial $t: $(tail -1 "$TRIAL_DIR/coord_${mode}_t${t}.log")"

        kill "$COORD_PID" 2>/dev/null || true
        wait "$COORD_PID" 2>/dev/null || true
        COORD_PID=0
        sleep 0.2
    done
done

# ---- baseline benchmark ------------------------------------------

echo ""
echo "=== Baseline (thread-pool): $TRIALS trials x $OPS ops ==="

for mode in read write mixed; do
    for t in $(seq 1 "$TRIALS"); do
        rm -f /tmp/bench_base.img
        ./octofs mkfs /tmp/bench_base.img $IMG_BLOCKS 2>/dev/null

        ./octofs baseline /tmp/bench_base.img $PORT_BASE $NUM_WORKERS \
            >/dev/null 2>&1 &
        BASE_PID=$!
        wait_for_port $PORT_BASE

        benchmarks/bench_client $HOST $PORT_BASE setup $NUM_FILES \
            $DATA_SIZE 2>/dev/null

        OUT="$TRIAL_DIR/base_${mode}_t${t}.csv"
        benchmarks/bench_client $HOST $PORT_BASE "$mode" $OPS \
            $DATA_SIZE > "$OUT" 2>"$TRIAL_DIR/base_${mode}_t${t}.log"

        echo "  $mode trial $t: $(tail -1 "$TRIAL_DIR/base_${mode}_t${t}.log")"

        kill "$BASE_PID" 2>/dev/null || true
        wait "$BASE_PID" 2>/dev/null || true
        BASE_PID=0
        sleep 0.2
    done
done

echo ""
echo "=== Done.  Raw data in $TRIAL_DIR/ ==="
echo "Run:  python3 benchmarks/analyze.py"
