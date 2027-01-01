#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-vararg-unwind.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_vararg_unwind.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/host"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64 riscv64+v); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("${arch%+v}-linux-gnu-g++" -static)
        run=("qemu-${arch%+v}")
        if [[ $arch == riscv64+v ]]; then run+=(-cpu max,vlen=128); fi
    fi
    for flags in 2 3; do
        "$work/host" "$arch" "$flags" >"$work/function.o"
        python3 -B testing/typed_vararg_lines.py "$arch" vararg_unwind "$work/function.o"
        "${compiler[@]}" -std=c++17 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables \
            -fomit-frame-pointer -Wl,-z,text tests/typed_vararg_unwind.cpp "$work/function.o" -o "$work/run"
        "${run[@]}" "$work/run"
    done
    echo "$arch typed variadic unwind passed (plain and optimized)"
done
