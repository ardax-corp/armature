#!/usr/bin/env bash
# Build the optional Linux in-process adapter and its generated C header.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
# Coil writes the output in place. Publish by rename so a running compiler
# keeps its original mapping when another build updates the adapter.
work=$(mktemp -d target/library-build.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --emit shared --release --fold-calls off --allow-memory \
    --root src --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    adapters/library.coil -o "$work/libarmature.so"
test -s "$work/armature.h"
test -s "$work/libarmature.so"
mv -f "$work/armature.h" target/armature.h
mv -f "$work/libarmature.so" target/libarmature.so
