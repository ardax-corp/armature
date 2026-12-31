#!/usr/bin/env bash
# Test direct and indirect C struct calls with a hidden result buffer.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/buffer-cleanup.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/buffer_cleanup.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    "$work/emit" "$arch" >"$work/buffer.o"
    "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
        -fomit-frame-pointer -Wl,-z,text tests/buffer_cleanup.cpp "$work/buffer.o" -o "$work/run"
    "${run[@]}" "$work/run"
    echo "$arch buffer cleanup passed (direct and indirect)"
done
