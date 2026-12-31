#!/usr/bin/env bash
# Linux only. Count allocator calls from a packaged Coil executable.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/validation.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" benchmarks/validation.coil \
    --emit obj -o "$work/probe.o"
cc -std=c11 -O2 -Wall -Wextra -Werror benchmarks/allocations.c \
    -Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc "$work/probe.o" \
    -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o "$work/probe"
test "$("$work/probe")" = 51200
