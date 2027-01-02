#!/usr/bin/env bash
# Build the opt-in Coil Wasm client separately from the generic C library.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target/coil-wasm
work=$(mktemp -d target/coil-wasm/build.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --emit shared --release --fold-calls off --allow-memory \
    --root src --root interface --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    adapters/coil_wasm/library.coil -o "$work/libarmature.so"
test -s "$work/armature.h"
test -s "$work/libarmature.so"
mv -f "$work/armature.h" "$work/libarmature.so" target/coil-wasm/
