#!/usr/bin/env bash
# Exercise real objects through the Coil shared-library ABI on native Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-runtime.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
"$coil" package --root "$stdlib" --emit shared --fold-calls off \
    testing/jit_values.coil -o "$work/libjit_values.so"
for source in runtime/linux_jit runtime/linux_frames tests/jit_runtime; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -I"$work" -Iinterface \
        -c "$source.c" -o "$work/${source##*/}.o"
done
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o"
ar rcs "$work/libjit_runtime_host.a" "$work/jit_runtime.o"
"$coil" package --root src --root interface --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_runtime_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_runtime_host=$work/libjit_runtime_host.a" \
    --link-arg="-L$work" --link-arg=-ljit_values testing/jit_runtime.coil -o "$work/test"
LD_LIBRARY_PATH="$work${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$work/test"
