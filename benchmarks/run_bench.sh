#!/bin/bash
set -euo pipefail

cd "$(dirname "$0")/.."

TRIALS=${1:-5}
OPS=${2:-20000}
CLIENT_COUNTS=${3:-"1 2 4 8 16"}

DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=4
IMG_BLOCKS=8192
HOST=127.0.0.1
PORT=19100
IMG=/tmp/octofs_bench.img

source benchmarks/common.sh

RUN_DIR="benchmarks/trials/bench_$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN_DIR"

build

echo "Writing to $RUN_DIR"
echo "Trials: $TRIALS"
echo "Operations per client: $OPS"
echo "Client counts: $CLIENT_COUNTS"

for t in $(seq 1 "$TRIALS"); do
    for mode in read write mixed; do
        for clients in $CLIENT_COUNTS; do
            for arch in base coord; do

                name="${arch}_${mode}_c${clients}_t${t}"

                echo "===== $name ====="

                start_server "$arch" "$RUN_DIR/${name}_server.log"

                run_client /dev/null "$RUN_DIR/${name}_setup.log" \
                    -m setup -f "$NUM_FILES" -s "$DATA_SIZE"

                pids=()

                for c in $(seq 1 "$clients"); do
                    timeout 300s benchmarks/bench_client \
                        -m "$mode" \
                        -n "$OPS" \
                        -f "$NUM_FILES" \
                        -s "$DATA_SIZE" \
                        "$HOST" "$PORT" \
                        >"$RUN_DIR/${name}_client${c}.csv" \
                        2>"$RUN_DIR/${name}_client${c}.log" &

                    pids+=("$!")
                done

                failed=0

                for pid in "${pids[@]}"; do
                    if ! wait "$pid"; then
                        failed=1
                    fi
                done

                if [ "$failed" -ne 0 ]; then
                    echo "ERROR: Client failed in $name" >&2
                    exit 1
                fi

                output="$RUN_DIR/${name}.csv"

                echo "op,type,start_us,latency_us,status" > "$output"

                for c in $(seq 1 "$clients"); do
                    tail -n +2 \
                        "$RUN_DIR/${name}_client${c}.csv" >> "$output"
                done

                awk -F, -v expected="$((clients * OPS))" '
                    NR > 1 {
                        count++
                        if ($5 != 0) errors++
                    }
                    END {
                        printf "Operations: %d, Errors: %d\n", count, errors
                        if (count != expected || errors > 0) exit 1
                    }
                ' "$output"

                stop_server

            done
        done
    done
done

echo "Done. Results: $RUN_DIR"
