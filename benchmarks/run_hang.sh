#!/bin/bash
#
# run_hang.sh: recovery of the coordinator from a hung (not crashed) worker.
#
# The coordinator runs with OCTOFS_FAULT=hang_on_read: the worker serving
# the client stops responding, but stays alive, at its first READ 1.5 s
# after it started.  The watchdog checks every 100 ms and kills a worker
# whose oldest in-flight request is older than 2 s; the coordinator then
# respawns the slot and redispatches the READ.  If recovery works, the
# client sees one slow operation and no failed operations.
#
# Usage (from any directory):  bash benchmarks/run_hang.sh [TRIALS]
# Each invocation writes to a new directory benchmarks/trials/hang_<time>/,
# with a per-trial summary in summary.txt.

set -euo pipefail
cd "$(dirname "$0")/.."                 # repo root

TRIALS=${1:-5}
RUN_SECS=5
DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=2
IMG_BLOCKS=8192
HOST=127.0.0.1
PORT=9302
IMG=/tmp/octofs_hang.img

source benchmarks/common.sh

RUN_DIR="benchmarks/trials/hang_$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN_DIR"
build
export OCTOFS_FAULT=hang_on_read
echo "Writing to $RUN_DIR ($TRIALS trials, ${RUN_SECS}s each)"

for t in $(seq 1 "$TRIALS"); do
    name="hang_t${t}"
    start_server coord "$RUN_DIR/${name}_server.log"
    run_client /dev/null /tmp/octofs_setup.log \
        -m setup -f "$NUM_FILES" -s "$DATA_SIZE"
    run_client "$RUN_DIR/$name.csv" "$RUN_DIR/$name.log" \
        -m mixed -d "$RUN_SECS" -f "$NUM_FILES" -s "$DATA_SIZE"
    stop_server

    {
        echo "$name:"
        awk -F, 'NR > 1 {
                     n++
                     if ($5 != 0) bad++
                     if ($4 > max) { max = $4; op = $1 }
                 }
                 END { printf "  ops %d, failed %d, slowest op #%d: %.1f ms\n",
                       n, bad, op, max / 1000 }' "$RUN_DIR/$name.csv"
        grep -E 'injected hang|no progress|recovery:|stats:' \
            "$RUN_DIR/${name}_server.log" | sed 's/^/  /' || true
    } | tee -a "$RUN_DIR/summary.txt"
done

echo "Done. Per-trial summary: $RUN_DIR/summary.txt"
