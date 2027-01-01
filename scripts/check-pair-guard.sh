#!/usr/bin/env bash
# Run after build-library.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/pair-guard.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
flags=(-std=c++17 -O2 -Wall -Wextra -Werror)
c++ "${flags[@]}" -DPAIR_GUARD_EMIT -I"$lib" -Iinterface tests/pair_guard.cpp \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(c++ -fPIE -pie)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    for mode in 2 3; do
        "$work/emit" "$arch" "$mode" > "$work/program.o"
        "${compiler[@]}" "${flags[@]}" -fasynchronous-unwind-tables -fomit-frame-pointer \
            -Wl,-z,text tests/pair_guard.cpp "$work/program.o" -o "$work/run"
        "${run[@]}" "$work/run"
    done
    echo "$arch managed pair guard cleanup passed (plain and optimized)"
done
