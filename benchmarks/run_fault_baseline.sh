#!/bin/bash
#
# run_fault_baseline.sh: client-observed MTTR of the thread-pool baseline.
#
# This is run_fault.sh for the baseline.  A thread cannot be killed on its
# own: SIGKILL sent to any thread, or a fatal signal such as SIGSEGV raised
# in one, ends the whole process.  So the fault is the same SIGKILL as in
# run_fault.sh, sent to the baseline's only process 1.5 s into a 3 s mixed
# run.  A supervisor loop restarts the server as soon as it exits, with no
# delay, so the result is a lower bound for a real process manager.  The
# disk image is kept across the restart.  The client (bench_client -r)
# reconnects and retries the interrupted operation; its file handles stay
# valid because the protocol is stateless.
#
# Usage (from any directory):  bash benchmarks/run_fault_baseline.sh [TRIALS]
# Writes benchmarks/trials/fault_base_<time>/ in run_fault.sh's format, so
#     python3 benchmarks/analyze.py benchmarks/trials/fault_base_<time>
# computes MTTR exactly as for the coordinator.

set -euo pipefail
cd "$(dirname "$0")/.."                 # repo root

TRIALS=${1:-5}
RUN_SECS=3
KILL_AT=1.5
DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=2                           # threads; matches run_fault.sh
IMG_BLOCKS=8192
HOST=127.0.0.1
PORT=9301
IMG=/tmp/octofs_fault_base.img
PID_FILE=/tmp/octofs_fault_base.pid
STOP_FILE=/tmp/octofs_fault_base.stop
SUP_PID=0

source benchmarks/common.sh

# supervise <log>: run the baseline and restart it whenever it exits, until
# STOP_FILE exists.  The current server PID is kept in PID_FILE.
supervise() {
    local log=$1 pid
    while [ ! -e "$STOP_FILE" ]; do
        ./octofs baseline "$IMG" "$PORT" "$NUM_WORKERS" 2>>"$log" &
        pid=$!
        echo "$pid" >"$PID_FILE"
        wait "$pid" || true
        if [ ! -e "$STOP_FILE" ]; then
            echo "supervisor: baseline exited, restarting" >>"$log"
        fi
    done
}

# start_supervised <log>: fresh image, start the supervisor, and wait for
# the "serving" line the baseline prints once it is listening.
start_supervised() {
    local log=$1
    rm -f "$IMG" "$STOP_FILE" "$PID_FILE"
    ./octofs mkfs "$IMG" "$IMG_BLOCKS"
    : >"$log"
    supervise "$log" &
    SUP_PID=$!
    for _ in $(seq 1 50); do
        grep -q serving "$log" 2>/dev/null && return 0
        sleep 0.1
    done
    echo "ERROR: baseline did not start:" >&2
    cat "$log" >&2
    return 1
}

# stop_supervised: tell the supervisor to stop, then kill the server.
stop_supervised() {
    [ "$SUP_PID" -gt 0 ] || return 0
    touch "$STOP_FILE"
    for _ in $(seq 1 50); do
        kill -0 "$SUP_PID" 2>/dev/null || break
        if [ -s "$PID_FILE" ]; then
            kill -KILL "$(cat "$PID_FILE")" 2>/dev/null || true
        fi
        sleep 0.1
    done
    wait "$SUP_PID" 2>/dev/null || true
    SUP_PID=0
    rm -f "$STOP_FILE" "$PID_FILE"
}

# kill_server_at <seconds>: SIGKILL the running baseline after <seconds>
# and print the kill time in inject_fault.py's format (CLOCK_REALTIME us).
kill_server_at() {
    python3 - "$PID_FILE" "$1" <<'EOF'
import os, signal, sys, time
pid_file, at = sys.argv[1], float(sys.argv[2])
time.sleep(at)
with open(pid_file) as f:
    pid = int(f.read())
kill_us = time.time_ns() // 1000
os.kill(pid, signal.SIGKILL)
print(f"kill_us={kill_us} pid={pid}")
EOF
}

trap 'stop_supervised; rm -f "$IMG"' EXIT

RUN_DIR="benchmarks/trials/fault_base_$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN_DIR"
build
echo "Writing to $RUN_DIR ($TRIALS trials, kill at ${KILL_AT}s of ${RUN_SECS}s)"

for t in $(seq 1 "$TRIALS"); do
    name="fault_t${t}"
    start_supervised "$RUN_DIR/${name}_baseline.log"
    run_client /dev/null /tmp/octofs_setup.log \
        -m setup -f "$NUM_FILES" -s "$DATA_SIZE"

    run_client "$RUN_DIR/$name.csv" "$RUN_DIR/$name.log" \
        -m mixed -d "$RUN_SECS" -f "$NUM_FILES" -s "$DATA_SIZE" -r &
    client_pid=$!
    kill_server_at "$KILL_AT" >"$RUN_DIR/$name.kill"
    wait "$client_pid"

    echo "  $name: $(cat "$RUN_DIR/$name.kill"); $(tail -1 "$RUN_DIR/$name.log")"
    stop_supervised
done

echo "Done. Analyze with: python3 benchmarks/analyze.py $RUN_DIR"
