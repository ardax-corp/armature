#!/usr/bin/env bash
# Compare loops compiled with and without each optional CPU feature. Times
# are native x86-64. RV64 counts executed instructions in an emulator.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/bench-cpu-features.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/cpu_features.coil -o "$work/emit"
python3 -B testing/cpu_features_bench.py "$work"
