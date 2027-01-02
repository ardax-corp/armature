#!/usr/bin/env bash
# Build the same fixtures used by the native C and C++ ABI checks.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
d=target/loongarch64
mkdir -p "$d"
for fixture in examples/data examples/graph_cleanup testing/loongarch64 testing/precision testing/variadic testing/tail_calls testing/jit_cleanup_image; do
    name=${fixture##*/}
    coil package --fold-calls off --root src --root testing --root examples \
        --root "${COIL_STDLIB:-../coil-stdlib/src}" "$fixture.coil" -o "$d/emit"
    "$d/emit" loongarch64 >"$d/$name.o"
done
layout=$("$d/emit" loongarch64 --layout)
printf 'static constexpr Layout layouts[] = {{%s}};\n' "${layout// /,}" >"$d/cleanup_layout.h"
readelf -Wr "$d/data.o" >"$d/relocations"
for kind in B26 GOT_PC_HI20 GOT_PC_LO12 32_PCREL 64; do
    grep -q "R_LARCH_$kind " "$d/relocations"
done
for fixture in vector_compare loongarch64_simd emit_exchange; do
    coil package --fold-calls off --root src --root testing \
        --root "${COIL_STDLIB:-../coil-stdlib/src}" "testing/$fixture.coil" -o "$d/emit"
    case "$fixture" in
        vector_compare) "$d/emit" loongarch64+lsx >"$d/vector_compare.o" ;;
        emit_exchange) "$d/emit" loongarch64 all >"$d/atomic_contention.o" ;;
        *) "$d/emit" >"$d/loongarch64_simd.o" ;;
    esac
done
