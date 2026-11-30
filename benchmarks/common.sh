# common.sh: helpers shared by run_bench.sh and run_fault.sh (sourced).
# The sourcing script sets IMG, IMG_BLOCKS, PORT, HOST and NUM_WORKERS first.

SERVER_PID=0

build() {
    make -s
    gcc -O2 -Wall -Wextra -Werror -std=c11 -Isrc \
        -o benchmarks/bench_client benchmarks/bench_client.c
}

# start_server <coord|base> <log>: fresh image, start the server, and wait
# for the "serving" line both servers print once they are listening.
start_server() {
    local arch=$1 log=$2
    rm -f "$IMG"
    ./octofs mkfs "$IMG" "$IMG_BLOCKS"
    if [ "$arch" = coord ]; then
        ./octofs server "$IMG" "$PORT" "$NUM_WORKERS" 2>"$log" &
    else
        ./octofs baseline "$IMG" "$PORT" "$NUM_WORKERS" 2>"$log" &
    fi
    SERVER_PID=$!
    for _ in $(seq 1 50); do
        grep -q serving "$log" 2>/dev/null && return 0
        kill -0 "$SERVER_PID" 2>/dev/null || break
        sleep 0.1
    done
    echo "ERROR: $arch server did not start:" >&2
    cat "$log" >&2
    return 1
}

# stop_server: SIGTERM, then SIGKILL if the server is still alive after
# 1 s.  The baseline only acts on SIGTERM once another connection arrives,
# so in practice it always needs the SIGKILL.
stop_server() {
    [ "$SERVER_PID" -gt 0 ] || return 0
    kill -TERM "$SERVER_PID" 2>/dev/null || true
    for _ in $(seq 1 10); do
        kill -0 "$SERVER_PID" 2>/dev/null || break
        sleep 0.1
    done
    kill -KILL "$SERVER_PID" 2>/dev/null || true
    wait "$SERVER_PID" 2>/dev/null || true
    SERVER_PID=0
}

# run_client <csv> <log> <bench_client options...>: show the log on failure.
run_client() {
    local csv=$1 log=$2
    shift 2
    if ! benchmarks/bench_client "$@" "$HOST" "$PORT" >"$csv" 2>"$log"; then
        echo "ERROR: bench_client $* failed:" >&2
        cat "$log" >&2
        return 1
    fi
}

cleanup() {
    stop_server
    rm -f "$IMG"
}
trap cleanup EXIT
