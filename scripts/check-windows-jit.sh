#!/usr/bin/env bash
# Build on the compilation host. The Windows job consumes the same image.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_jit.coil -o target/windows-jit-builder
target/windows-jit-builder >target/windows-jit.bin
python3 tests/jit_fixture.py windows
