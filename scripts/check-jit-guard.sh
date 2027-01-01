#!/usr/bin/env bash
# Check cleanup before a throwing guard reporter and through its callers.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-guard.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
flags=(-O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables)
for source in linux_jit linux_frames; do
    cc -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
done
c++ -std=c++17 "${flags[@]}" -Iinterface -c tests/jit_guard.cpp -o "$work/host.o"
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o"
ar rcs "$work/libjit_guard_host.a" "$work/host.o"
"$coil" package --root src --root interface --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_guard_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_guard_host=$work/libjit_guard_host.a" \
    --link-arg=-lstdc++ --link-arg=-lgcc_s \
    testing/jit_guard.coil -o "$work/test"
"$work/test"
