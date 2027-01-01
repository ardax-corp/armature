#!/usr/bin/env bash
# Native Linux registration, stack walking and unloading of JIT frames.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-unwind.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
for source in runtime/linux_jit runtime/linux_frames examples/jit_unwind_host; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables \
        -c "$source.c" -o "$work/${source##*/}.o"
done
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o"
ar rcs "$work/libjit_unwind_host.a" "$work/jit_unwind_host.o"
"${COIL:-coil}" package --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_unwind_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_unwind_host=$work/libjit_unwind_host.a" \
    examples/jit_unwind.coil -o "$work/jit-unwind"
"$work/jit-unwind"
