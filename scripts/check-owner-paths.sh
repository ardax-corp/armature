#!/usr/bin/env bash
# Fail every host call in turn and count the rows that generated code owns.
# --cross adds statically linked AArch64 and RV64 guests under QEMU.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/owner-paths.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/owner_paths.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
check() {
    local arch=$1 dir="$work/$1" cc=cc cxx=c++ static=() run=()
    mkdir "$dir"
    if [[ $arch != x86_64 ]]; then
        cc="$arch-linux-gnu-gcc" cxx="$arch-linux-gnu-g++" static=(-static) run=("qemu-$arch")
    fi
    local flags=(-O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer -pthread)
    "$work/emit" "$arch" >"$dir/object.o"
    "$work/emit" "$arch" --image >"$dir/image.bin"
    "$work/emit" "$arch" --layout >"$dir/owner_layout.h"
    "$cxx" -std=c++17 "${flags[@]}" "${static[@]}" tests/owner_paths.cpp "$dir/object.o" -o "$dir/object"
    "${run[@]}" "$dir/object"
    for source in linux_jit linux_frames; do
        "$cc" -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$dir/$source.o"
    done
    "$cxx" -std=c++17 "${flags[@]}" "${static[@]}" -DIMAGE -Iruntime -I"$dir" tests/owner_paths.cpp \
        "$dir/linux_jit.o" "$dir/linux_frames.o" -o "$dir/image"
    "${run[@]}" "$dir/image" "$dir/image.bin"
    echo "$arch ownership passed on every exit"
}
jobs=()
for arch in "${targets[@]}"; do check "$arch" & jobs+=($!); done
for job in "${jobs[@]}"; do wait "$job"; done
