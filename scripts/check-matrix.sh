#!/usr/bin/env bash
# Check typed graphs against a Python interpreter, one process per target.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
coil package --release --fold-calls off --allow-read --root src --root testing \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/matrix.coil -o target/test-matrix
if [[ " $* " == *" --arch"* ]]; then
    exec python3 -B testing/matrix.py "$@"
fi
runs=()
for arch in x86_64 aarch64 riscv64 x86_64-windows x86_64-macos aarch64-macos x86_64+popcnt+lzcnt+bmi1+bmi2 riscv64+zba+zbb \
    wasm32 wasm32+pointers; do
    python3 -B testing/matrix.py "$@" --arch "$arch" &
    runs+=($!)
done
failed=0
for run in "${runs[@]}"; do
    wait "$run" || failed=1
done
exit $failed
