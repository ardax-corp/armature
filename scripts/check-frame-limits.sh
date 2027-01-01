#!/usr/bin/env bash
# Run frames, stack displacements and far branches at each encoding limit.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/frames.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil package --release --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/frame_limits.coil -o "$work/emit"
for arch in x86_64 aarch64 riscv64; do
    "$work/emit" "$arch" >"$work/$arch.o"
    "$work/emit" "$arch" list >"$work/$arch.h"
    flags=(-std=c11 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables "-DFRAME_CASES=\"$PWD/$work/$arch.h\""
        tests/frame_limits.c "$work/$arch.o" -o "$work/run")
    if [[ $arch == "$(uname -m)" ]]; then
        cc "${flags[@]}"
        "$work/run"
    elif [[ ${1:-} == --cross ]]; then
        "$arch-linux-gnu-gcc" -static "${flags[@]}"
        "qemu-$arch" "$work/run"
    else
        continue
    fi
    echo "$arch frame limits passed"
done
