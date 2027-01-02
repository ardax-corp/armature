#!/usr/bin/env bash
# Link the cross-compiled graphs with the destination's native C compiler.
# CC selects another compiler and RUNNER a program that starts the result.
set -euo pipefail
arch=$1
fixtures=$2
cc=(${CC:-clang})
run() {
    if [[ -n ${RUNNER:-} ]]; then "$RUNNER" "$1"; else "$1"; fi
}
for group in switch reduction exchange bits variadic large_frames indexed_access vector_compare vector_search vector_counted vector_find select overflow leaf_pressure; do
    case $group in
        switch) src=tests/switch_run.c ;;
        reduction) src=tests/vector_reductions.c ;;
        exchange|bits) src="tests/atomic_$group.c" ;;
        *) src="tests/$group.c" ;;
    esac
    output="$fixtures/$arch-$group.exe"
    "${cc[@]}" -std=c11 -O2 -Wall -Wextra -Werror "$src" "$fixtures/$arch-$group.o" -o "$output"
    run "$output"
    echo "$arch $group passed"
done
