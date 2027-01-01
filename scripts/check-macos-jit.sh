#!/usr/bin/env bash
# Cross-compile once for each native runner and check rebasing locally.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/macos_jit.coil -o target/macos-jit-builder
for arch in x86_64-macos aarch64-macos; do
    target/macos-jit-builder "$arch" >"target/$arch-jit.bin"
    python3 tests/jit_fixture.py "$arch"
done
