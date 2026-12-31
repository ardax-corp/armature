#!/usr/bin/env bash
# Build the Coil loader and its native ABI shim on the Linux host.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-host.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
"$coil" test --allow-memory --root src --root "$stdlib" testing/image_memory.coil
for source in runtime/linux_jit examples/jit_host; do
    name=${source##*/}
    cc -std=c11 -Wall -Wextra -Werror -O2 -fPIC -c "$source.c" -o "$work/$name.o"
    ar rcs "$work/lib$name.a" "$work/$name.o"
done
cc -std=c11 -Wall -Wextra -Werror -O2 -fPIC -c runtime/linux_frames.c -o "$work/linux_frames.o"
ar rcs "$work/liblinux_jit.a" "$work/linux_frames.o"
"$coil" package --root src --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_host \
    --link-static "armature_jit=$work/liblinux_jit.a" --link-static "jit_host=$work/libjit_host.a" \
    examples/jit.coil -o "$work/jit"
"$work/jit"

# Exercise the RVV capability checks even on x86-64 CI.
cc -std=c11 -Wall -Wextra -Werror -O2 -fPIC -Iruntime -c tests/jit_profile.c -o "$work/profile.o"
ar rcs "$work/libprofile.a" "$work/profile.o"
"$coil" package --root src --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --link-static "armature_jit=$work/libprofile.a" \
    testing/jit_profile.coil -o "$work/profile"
"$work/profile"
