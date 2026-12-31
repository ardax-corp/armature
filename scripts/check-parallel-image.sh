#!/usr/bin/env bash
# Compare direct and scheduled JIT layouts and execute the latter on Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/parallel-image.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/parallel-image.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    compiler=(cc)
    run=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-gcc" -static)
        run=("qemu-$arch")
    fi
    "$work/emit" "$arch" >"$work/image"
    "${compiler[@]}" -std=c11 -O2 -Wall -Wextra -Werror -fomit-frame-pointer \
        -fasynchronous-unwind-tables -Iruntime runtime/linux_jit.c runtime/linux_frames.c \
        examples/jit_unwind_host.c tests/parallel_image.c -o "$work/run"
    "${run[@]}" "$work/run" <"$work/image"
    echo "$arch parallel image parity and JIT stack walk passed"
done
