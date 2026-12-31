#!/usr/bin/env bash
# Exercise the Linux mapping API with real Armature code and two import sets.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/jit-image.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/image.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(cc)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-gcc" -static)
        run=("qemu-$arch")
    fi
    flags=(-std=c11 -O2 -Wall -Wextra -Werror -Iruntime -I"$work" runtime/linux_jit.c)
    "${compiler[@]}" "${flags[@]}" tests/jit_memory.c -o "$work/memory"
    "${run[@]}" "$work/memory"
    if [[ $arch == riscv64 ]]; then
        "${compiler[@]}" "${flags[@]}" tests/jit_rvv.c -Wl,--wrap=getauxval,--wrap=prctl -o "$work/rvv"
        "${run[@]}" "$work/rvv"
        "$work/emit" --rvv-page >"$work/rvv.bin"
        "${compiler[@]}" "${flags[@]}" tests/jit_vector.c -o "$work/vector"
        # The statically linked guest libc can require RVA23, including Zcb and Zicond.
        for bits in 128 512; do
            "${run[@]}" -cpu "max,vlen=$bits" "$work/vector" <"$work/rvv.bin"
        done
    fi
    "${compiler[@]}" -std=c11 -O2 -Wall -Wextra -Werror -Iruntime \
        runtime/linux_frames.c tests/jit_frames.c -o "$work/frames"
    "${run[@]}" "$work/frames"
    "${compiler[@]}" -std=c11 -O2 -Wall -Wextra -Werror -Iruntime -pthread \
        runtime/linux_debug.c tests/jit_debug.c -o "$work/debug"
    "${run[@]}" "$work/debug"

    for placement in low high; do
        "$work/emit" "$arch" "$placement" >"$work/$placement.bin"
        layout=$("$work/emit" "$arch" "$placement" --layout)
        printf 'static const struct Layout %s = {%s};\n' "$placement" "${layout// /,}"
    done >"$work/image_layout.h"
    "${compiler[@]}" "${flags[@]}" tests/jit_image.c -o "$work/call"
    "${run[@]}" "$work/call" "$work/low.bin" "$work/high.bin"
    echo "$arch Linux JIT memory and image calls passed"
done
