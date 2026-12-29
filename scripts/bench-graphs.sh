#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
mkdir -p target
coil package --release --fold-calls off --allow-read --allow-write \
    --root src --root adapters --root "$stdlib" benchmarks/graphs.coil -o target/bench-graphs
coil dissect --fold-calls off --root "$stdlib" --fn series adapters/fixtures/integer.coil > target/bench-series.mir
coil targets | sed -n "1p"
python3 benchmarks/report.py "$@"
