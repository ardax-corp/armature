#!/usr/bin/env bash
# Build the typed C interface as a Linux shared library, with its generated
# header. It uses only src/ and interface/, no language adapter.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
# Coil writes the output in place. Publish by rename so a running compiler
# keeps its original mapping when another build updates the library.
work=$(mktemp -d target/library-build.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --emit shared --release --fold-calls off --allow-memory \
    --root src --root interface --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    interface/library.coil -o "$work/libarmature.so"
test -s "$work/armature.h"
test -s "$work/libarmature.so"
mv -f "$work/armature.h" target/armature.h
mv -f "$work/libarmature.so" target/libarmature.so
