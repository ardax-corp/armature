#!/usr/bin/env bash
# Build the optional Linux in-process adapter and its generated C header.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
"${COIL:-coil}" package --emit shared --release --fold-calls off --allow-memory \
    --root src --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    adapters/library.coil -o target/libarmature.so
