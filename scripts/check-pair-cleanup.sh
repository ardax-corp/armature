#!/usr/bin/env bash
# Exercise a protected C struct call, including a pair at the register/stack boundary.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/pair-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/pair_cleanup.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    "$work/emit" "$arch" >"$work/pair.o"
    "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
        -fomit-frame-pointer -Wl,-z,text -DPAIR_INDIRECT tests/pair_cleanup.cpp "$work/pair.o" -o "$work/run"
    "${run[@]}" "$work/run"
    echo "$arch pair cleanup passed (direct and indirect)"
done
