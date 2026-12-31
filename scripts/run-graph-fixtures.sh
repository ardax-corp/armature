#!/usr/bin/env bash
# Link the cross-compiled graphs with the destination's native C compiler.
set -euo pipefail
arch=$1
fixtures=$2
for group in switch reduction exchange bits variadic large_frames indexed_access vector_compare vector_search; do
    src=tests/switch_run.c
    if [[ $group == reduction ]]; then src=tests/vector_reductions.c; fi
    if [[ $group == exchange ]]; then src=tests/atomic_exchange.c; fi
    if [[ $group == bits ]]; then src=tests/atomic_bits.c; fi
    if [[ $group == variadic ]]; then src=tests/variadic.c; fi
    if [[ $group == large_frames ]]; then src=tests/large_frames.c; fi
    if [[ $group == indexed_access ]]; then src=tests/indexed_access.c; fi
    if [[ $group == vector_* ]]; then src="tests/$group.c"; fi
    output="$fixtures/$arch-$group.exe"
    clang -std=c11 -O2 -Wall -Wextra -Werror "$src" "$fixtures/$arch-$group.o" -o "$output"
    "$output"
    echo "$arch $group passed"
done
