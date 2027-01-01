#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
mkdir -p target
if [[ ${1:-} == --instructions ]]; then
    shift
    command -v valgrind >/dev/null || { echo "Install Valgrind with Callgrind" >&2; exit 1; }
    "${COIL:-coil}" package --release --fold-calls off --allow-write \
        --root src --root testing --root "$stdlib" benchmarks/stages.coil -o target/bench-stages
    exec python3 benchmarks/stages.py "$@"
fi
build=(--release --fold-calls off --allow-read --allow-write
    --root src --root interface --root adapters --root testing --root "$stdlib" benchmarks/graphs.coil)
if [[ " $* " == *" --allocations "* ]]; then
    if [[ $(uname -s) != Linux ]]; then
        echo "--allocations requires Linux and a linker supporting --wrap" >&2
        exit 1
    fi
    "${COIL:-coil}" package "${build[@]}" --emit obj -o target/count-graphs.o
    link=(target/count-graphs.o -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
    cc "${link[@]}" -o target/bench-graphs
    cc -std=c11 -O2 -Wall -Wextra -Werror benchmarks/allocations.c \
        -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc "${link[@]}" -o target/count-graphs
else
    "${COIL:-coil}" package "${build[@]}" -o target/bench-graphs
fi
"${COIL:-coil}" dissect --fold-calls off --root "$stdlib" --fn series adapters/fixtures/integer.coil > target/bench-series.mir
"${COIL:-coil}" targets | sed -n "1p"
python3 benchmarks/report.py "$@"
