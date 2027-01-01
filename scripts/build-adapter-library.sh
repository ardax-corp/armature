#!/usr/bin/env bash
# Build the Coil adapter's in-process library into target/adapter. It adds
# native MIR sections to the typed entry points of build-library.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target/adapter
# Publish by rename, so a running compiler keeps its original mapping.
work=$(mktemp -d target/library-build.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --emit shared --release --fold-calls off --allow-memory \
    --root src --root interface --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    adapters/library.coil -o "$work/libarmature.so"
test -s "$work/armature.h"
test -s "$work/libarmature.so"
mv -f "$work/armature.h" target/adapter/armature.h
mv -f "$work/libarmature.so" target/adapter/libarmature.so
