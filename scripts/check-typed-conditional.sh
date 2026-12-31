#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-conditional.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iadapters tests/typed_host.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/host"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    for flags in 2 3; do
        "$work/host" "$arch" "$flags" conditional >"$work/conditional.o"
        "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
            -fomit-frame-pointer -Wl,-z,text tests/typed_conditional.cpp "$work/conditional.o" -o "$work/run"
        "${run[@]}" "$work/run"
    done
    echo "$arch conditional ownership passed (plain and optimized)"
done
