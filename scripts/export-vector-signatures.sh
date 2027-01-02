#!/usr/bin/env bash
# Write ordinary signatures with vectors for the systems that Linux can't run
# directly. scripts/run-graph-fixtures.sh links and runs them. The code for
# macOS also runs here, in an emulator with a caller from Clang.
# The Linux ABIs are in scripts/check-vector-abi.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
out=${ARMATURE_GRAPH_FIXTURES:-target/graph-fixtures}
mkdir -p target "$out"
work=$(mktemp -d target/vector-signatures.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/vector_signature.coil -o "$work/emit"
for target in x86_64-windows x86_64-macos aarch64-macos; do
    mkdir -p "$out/$target-vector-signatures"
    "$work/emit" "c-${target#*-}" plain 7 >"$out/$target-vector-signatures/vector_signature.h"
    for mode in frames plain; do
        "$work/emit" "$target" "$mode" 7 >"$out/$target-vector-signatures-$mode.o"
    done
    echo "$target vector signatures written"
    [[ $target == *-macos ]] || continue
    arch=${target%-macos}
    if [[ $arch == aarch64 ]]; then arch=arm64; fi
    clang -target "$arch-apple-macos11" -ffreestanding -fno-stack-protector -std=gnu11 -O2 \
        -Wall -Wextra -Werror -DPLAIN -DFREESTANDING "-I$out/$target-vector-signatures" \
        -c tests/vector_signature.c -o "$work/caller.o"
    for mode in frames plain; do
        scripts/ld64.sh -arch "$arch" -platform_version macos 11.0 11.0 -no_fixup_chains \
            -e _main -o "$work/linked" "$work/caller.o" "$out/$target-vector-signatures-$mode.o"
        python3 tests/run_macho.py "$work/linked"
    done
    echo "$target vector signatures passed"
done
