#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux. Fail every host call of random
# typed programs in turn and count the owners they release. --cross adds
# AArch64 and RV64 under QEMU. Set ARMATURE_OWNER_SEEDS for a longer run and
# ARMATURE_OWNER_FIRST for other programs.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-owners.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
warnings=(-std=c++17 -O2 -Wall -Wextra -Werror -Iinterface)
c++ "${warnings[@]}" -DPRODUCER -I"$lib" tests/typed_owners.cpp \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
first=${ARMATURE_OWNER_FIRST:-0} count=${ARMATURE_OWNER_SEEDS:-8}
check() {
    local arch=$1 compiler=(c++) run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-g++" -static) run=("qemu-$arch")
        # The system unwinder signs return addresses. Emulating that takes
        # most of the run, so pick a CPU where those instructions do nothing.
        if [[ $arch == aarch64 ]]; then run+=(-cpu cortex-a57); fi
    fi
    "${compiler[@]}" "${warnings[@]}" -fasynchronous-unwind-tables -fomit-frame-pointer \
        -c tests/typed_owners.cpp -o "$work/$arch-host.o"
    for ((seed = first; seed < first + count; ++seed)); do
        # Flag 1 optimizes. Flag 2 adds unwind tables, exceptions and checks.
        for flags in 0 1 2 3; do
            "$work/emit" "$arch" "$flags" "$seed" >"$work/$arch.o"
            "${compiler[@]}" "$work/$arch-host.o" "$work/$arch.o" -o "$work/$arch"
            "${run[@]}" "$work/$arch" "$flags" "$seed" >"$work/$arch.log"
        done
    done
    echo "$arch releases every owner once in $count groups of random programs (with and without exceptions)"
}
jobs=()
for arch in "${targets[@]}"; do check "$arch" & jobs+=($!); done
for job in "${jobs[@]}"; do wait "$job"; done
