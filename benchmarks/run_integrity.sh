#!/bin/bash

set -euo pipefail

cd "$(dirname "$0")/.."

DATA_SIZE=4096
NUM_FILES=64
NUM_WORKERS=4
IMG_BLOCKS=8192
HOST=127.0.0.1
PORT=19101
IMG=/tmp/octofs_integrity.img

source benchmarks/common.sh

RUN_DIR="benchmarks/trials/integrity_$(date +%Y%m%d-%H%M%S)"
mkdir -p "$RUN_DIR"

build

ROOT_INO=$(gcc -dM -E -Isrc -include octofs_disk.h - </dev/null | awk '$2 == "ROOT_INODE" {print $3}')
ROOT_GENERATION=$(gcc -dM -E -Isrc -include octofs_disk.h - </dev/null | awk '$2 == "ROOT_GEN" {print $3}')

echo "Root inode: $ROOT_INO"
echo "Root generation: $ROOT_GENERATION"

for clients in 1 2 4 8 16; do
    for arch in base coord; do
        name="${arch}_c${clients}"

        echo "===== $name ====="

        start_server "$arch" "$RUN_DIR/${name}_server.log"

        run_client /dev/null "$RUN_DIR/${name}_setup.log" \
            -m setup -f "$NUM_FILES" -s "$DATA_SIZE"

        python3 benchmarks/check_integrity.py \
            "$PORT" "$clients" "$ROOT_INO" "$ROOT_GENERATION" \
            | tee "$RUN_DIR/${name}.log"

        stop_server
    done
done

echo "Done. Integrity results: $RUN_DIR"
