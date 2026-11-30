#!/bin/bash
#
# run_bench.sh: no-fault benchmark of the baseline (thread pool) and the
# coordinator (OctoFS), one client, read / write / mixed workloads.
#
# Usage (from any directory):  bash benchmarks/run_bench.sh [TRIALS] [OPS]
# Each invocation writes to a new directory benchmarks/trials/bench_<time>/.
# Trials of the two architectures are interleaved so slow drift in the VM
# affects both equally.

set -euo pipefail
cd "$(dirname "$0")/.."                 # repo root

TRIALS=${1:-5}
OPS=${2:-20000}
DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=4      # worker processes (coordinator) = worker threads (baseline)
IMG_BLOCKS=8192    # 32 MB image
HOST=127.0.0.1
PORT=9100
IMG=/tmp/octofs_bench.img

source benchmarks/common.sh

RUN_DIR="benchmarks/trials/bench_$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN_DIR"
build
echo "Writing to $RUN_DIR ($TRIALS trials x $OPS ops, $NUM_WORKERS workers)"

for t in $(seq 1 "$TRIALS"); do
    for mode in read write mixed; do
        for arch in base coord; do
            name="${arch}_${mode}_t${t}"
            start_server "$arch" "$RUN_DIR/${name}_server.log"
            run_client /dev/null /tmp/octofs_setup.log \
                -m setup -f "$NUM_FILES" -s "$DATA_SIZE"
            run_client "$RUN_DIR/$name.csv" "$RUN_DIR/$name.log" \
                -m "$mode" -n "$OPS" -f "$NUM_FILES" -s "$DATA_SIZE"
            echo "  $name: $(tail -1 "$RUN_DIR/$name.log")"
            stop_server
        done
    done
done

echo "Done. Analyze with: python3 benchmarks/analyze.py $RUN_DIR"
