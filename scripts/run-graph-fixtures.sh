#!/usr/bin/env bash
# Link the cross-compiled graphs with the destination's native C compiler.
# CC selects another compiler and RUNNER a program that starts the result.
set -euo pipefail
arch=$1
fixtures=$2
cc=(${CC:-clang})
run() {
    if [[ -n ${RUNNER:-} ]]; then "$RUNNER" "$@"; else "$@"; fi
}
for group in switch reduction exchange bits variadic large_frames indexed_access vector_compare vector_shift vector_search vector_counted vector_find vector_pairs select overflow leaf_pressure; do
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
# Vectors beside scalars and records in ordinary signatures.
if [[ $arch == *-windows ]]; then
    for mode in frames plain; do
        output="$fixtures/$arch-vector-signatures-$mode.exe"
        flags=(-funwind-tables "-I$fixtures/$arch-vector-signatures")
        if [[ $mode == plain ]]; then flags+=(-DPLAIN); fi
        "${cc[@]}" -std=gnu11 -O2 -Wall -Wextra -Werror "${flags[@]}" tests/vector_signature.c \
            "$fixtures/$arch-vector-signatures-$mode.o" -o "$output"
        run "$output"
    done
    echo "$arch vector signatures passed"
fi
# Optional CPU instructions. Every machine that runs these fixtures has all of
# them, so the loader must report exactly that set before the code runs.
objects=("$fixtures/$arch-cpu-base.o" "$fixtures/$arch-cpu-tuned.o")
case $arch in
    *-windows) runtime=runtime/windows_jit.c features=60 ;;
    x86_64-macos) runtime=runtime/macos_jit.c features=60 ;;
    aarch64-macos)
        runtime=runtime/macos_jit.c features=64
        objects+=("$fixtures/$arch-cpu-atomics.o" -DATOMICS) ;;
esac
output="$fixtures/$arch-cpu.exe"
"${cc[@]}" -std=gnu11 -O2 -Wall -Wextra -Werror -Iruntime tests/cpu_features.c "$runtime" \
    "${objects[@]}" -o "$output"
run "$output" "$features" "$features"
echo "$arch optional CPU instructions passed"
