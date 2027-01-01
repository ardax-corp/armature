#!/usr/bin/env bash
# Atomic helpers and generated functions that call them as external symbols.
# Only the helper object requires RISC-V A.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/atomics.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/emit_atomics.coil -o "$work/emit"
LC_ALL=C python3 -B testing/atomic_check.py "$work"
# The native CI jobs link these with their own platform compiler.
if [[ -n ${ARMATURE_GRAPH_FIXTURES:-} ]]; then
    mkdir -p "$ARMATURE_GRAPH_FIXTURES"
    for arch in x86_64-macos aarch64-macos x86_64-windows; do
        "$work/emit" "$arch" helpers >"$ARMATURE_GRAPH_FIXTURES/$arch-atomics.o"
        "$work/emit" "$arch" calls >"$ARMATURE_GRAPH_FIXTURES/$arch-atomic-calls.o"
    done
fi
host=$(uname -m)
objects=("$work/$host-atomic-calls.o" "$work/$host-atomics.o")
cc -O2 -Wall -Wextra -Werror -pthread tests/atomics.c "${objects[@]}" -o "$work/threads"
"$work/threads"
c++ -std=c++17 -O2 -Wall -Wextra -Werror -pthread tests/platform_atomics.cpp "${objects[@]}" -o "$work/platform"
"$work/platform"
echo "$host concurrent compare-exchange and fetch-add passed"
for arch in aarch64 riscv64; do
    flags=()
    if [[ $arch == riscv64 ]]; then flags=(-march=rv64imfd -mabi=lp64d); fi
    clang "--target=$arch-linux-gnu" "${flags[@]}" -fuse-ld=lld \
        -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
        -DCROSS_ENTRY -Wl,-e,_start tests/atomics.c "$work/$arch-atomic-calls.o" \
        "$work/$arch-atomics.o" -o "$work/$arch-check"
    "qemu-$arch" "$work/$arch-check"
    echo "$arch atomic word operations passed"
done
readelf -A "$work/riscv64-check" | grep -F '_a2p1_'
