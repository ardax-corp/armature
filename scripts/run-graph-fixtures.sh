#!/usr/bin/env bash
# Link the cross-compiled graphs with the destination's native C compiler.
set -euo pipefail
arch=$1
fixtures=$2
for group in switch reduction exchange bits variadic large_frames indexed_access vector_compare vector_search vector_counted select overflow leaf_pressure; do
    case $group in
        switch) src=tests/switch_run.c ;;
        reduction) src=tests/vector_reductions.c ;;
        exchange|bits) src="tests/atomic_$group.c" ;;
        *) src="tests/$group.c" ;;
    esac
    output="$fixtures/$arch-$group.exe"
    clang -std=c11 -O2 -Wall -Wextra -Werror "$src" "$fixtures/$arch-$group.o" -o "$output"
    "$output"
    echo "$arch $group passed"
done
