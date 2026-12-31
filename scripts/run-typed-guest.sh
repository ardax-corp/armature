#!/usr/bin/env bash
# Shared by the graph and typed cleanup fixtures. The host executable
# emits a plan and the guest supplies real addresses before publication.
set -euo pipefail
work=$1
mode=${2:-typed}
flags=(-O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables)
case $mode in
    typed)
        emit="$work/typed-jit"
        options=(--image)
        defines=(-DTYPED_JIT)
        source_file=tests/typed_jit_host.cpp
        ;;
    graph)
        emit="$work/emit"
        options=()
        defines=()
        source_file=examples/jit_cleanup_host.cpp
        ;;
    *) exit 2 ;;
esac
for arch in x86_64 aarch64 riscv64; do
    cc=cc
    compiler=(g++)
    run=()
    if [[ $arch != x86_64 ]]; then
        cc="$arch-linux-gnu-gcc"
        compiler=("$arch-linux-gnu-g++" -static)
        run=("qemu-$arch")
    fi
    "$emit" "$arch" "${options[@]}" >"$work/image"
    layout=$("$emit" "$arch" --layout)
    printf 'static const Layout layout = {%s};\n' "${layout// /,}" >"$work/cleanup_layout.h"
    for source in linux_jit linux_frames; do
        "$cc" -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
    done
    "${compiler[@]}" -std=c++17 "${flags[@]}" -I"$work" -Iruntime -Iadapters "${defines[@]}" tests/jit_cleanup_image.cpp \
        "$source_file" "$work/linux_jit.o" "$work/linux_frames.o" -o "$work/throw"
    "${run[@]}" "$work/throw" "$work/image"
    echo "$arch Linux $mode JIT cleanup and resume passed"
done
