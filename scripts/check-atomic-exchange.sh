#!/usr/bin/env bash
# Standalone helper generation has no dependency on the Coil MIR adapter.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/exchange.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/emit_exchange.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64+a x86_64-macos aarch64-macos x86_64-windows; do
    obj="$work/$arch-exchange.o"
    "$work/emit" "$arch" >"$obj"
    bits="$work/$arch-bits.o"
    "$work/emit" "$arch" bits >"$bits"
    if [[ $arch == *-* ]]; then
        if [[ -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_GRAPH_FIXTURES"
            cp "$obj" "$bits" "$ARMATURE_GRAPH_FIXTURES/"
        fi
        continue
    fi
    flags=()
    if [[ $arch == x86_64 ]]; then
        flags+=(-DTHREAD_CHECK -pthread)
    elif [[ ${1:-} != --cross ]]; then
        continue
    fi
    scripts/run-linux-fixture.sh "${arch%+a}" "$work/run" "${flags[@]}" tests/atomic_exchange.c "$obj"
    scripts/run-linux-fixture.sh "${arch%+a}" "$work/run" "${flags[@]}" tests/atomic_bits.c "$bits"
    # The guest needs a C library and threads for real contention.
    "$work/emit" "$arch" all >"$work/$arch-all.o"
    compiler=(cc)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("${arch%+a}-linux-gnu-gcc" -static)
        run=("qemu-${arch%+a}")
    fi
    "${compiler[@]}" -std=c11 -D_GNU_SOURCE -O2 -Wall -Wextra -Werror -pthread \
        tests/atomic_contention.c "$work/$arch-all.o" -o "$work/contention"
    "${run[@]}" "$work/contention"
    echo "$arch exchange and bitwise atomics passed"
done
if [[ ${1:-} == --cross ]]; then
    LC_ALL=C python3 -B testing/exchange_check.py "$work"
fi
