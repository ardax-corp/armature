#!/usr/bin/env bash
# Build the programs behind bench-costs.sh, bench-compare.sh and bench-kernels.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
# Link the timed and the counting executable from one packaged object.
"${COIL:-coil}" package --release --auto-par off --fold-calls off --allow-read --allow-write \
    --root src --root testing --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    benchmarks/costs.coil --emit obj -o target/costs.o
link=(target/costs.o -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
cc "${link[@]}" -o target/bench-costs
cc -std=c11 -O2 -Wall -Wextra -Werror benchmarks/allocations.c \
    -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc "${link[@]}" -o target/count-costs
cc -std=c11 -O2 -Wall -Wextra -Werror benchmarks/costs.c -o target/run-costs
cc -std=c11 -O2 -Wall -Wextra -Werror -DBUFFER=32768 benchmarks/costs.c -o target/run-kernels
