#!/bin/bash
#
# run_fault.sh: MTTR of the coordinator when a worker is killed mid-run.
#
# Each trial starts the coordinator, creates the files, runs one client
# with a mixed workload for RUN_SECS seconds, and KILL_AT seconds in
# SIGKILLs the worker serving that client (benchmarks/inject_fault.py).
# analyze.py then computes MTTR from the client's CSV and the kill time.
#
# Usage (from any directory):  bash benchmarks/run_fault.sh [TRIALS]
# Each invocation writes to a new directory benchmarks/trials/fault_<time>/.

set -euo pipefail
cd "$(dirname "$0")/.."                 # repo root

TRIALS=${1:-5}
RUN_SECS=3
KILL_AT=1.5
DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=2
IMG_BLOCKS=8192
HOST=127.0.0.1
PORT=9300
IMG=/tmp/octofs_fault.img

source benchmarks/common.sh

RUN_DIR="benchmarks/trials/fault_$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN_DIR"
build
echo "Writing to $RUN_DIR ($TRIALS trials, kill at ${KILL_AT}s of ${RUN_SECS}s)"

for t in $(seq 1 "$TRIALS"); do
    name="fault_t${t}"
    start_server coord "$RUN_DIR/${name}_server.log"
    run_client /dev/null /tmp/octofs_setup.log \
        -m setup -f "$NUM_FILES" -s "$DATA_SIZE"

    run_client "$RUN_DIR/$name.csv" "$RUN_DIR/$name.log" \
        -m mixed -d "$RUN_SECS" -f "$NUM_FILES" -s "$DATA_SIZE" &
    client_pid=$!
    python3 benchmarks/inject_fault.py "$RUN_DIR/${name}_server.log" \
        "$KILL_AT" >"$RUN_DIR/$name.kill"
    wait "$client_pid"

    echo "  $name: $(cat "$RUN_DIR/$name.kill"); $(tail -1 "$RUN_DIR/$name.log")"
    stop_server
done

echo "Done. Analyze with: python3 benchmarks/analyze.py $RUN_DIR"
