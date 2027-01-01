#!/usr/bin/env bash
# Contain real Coil panics, then unwind through a typed JIT caller.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-panic.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil=${COIL:-coil}
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
"$coil" package --root "$stdlib" --emit shared --fold-calls off \
    testing/panic_values.coil -o "$work/libpanic_values.so"
flags=(-O2 -Wall -Wextra -Werror -fPIC -fomit-frame-pointer -fasynchronous-unwind-tables)
for source in linux_jit linux_frames; do
    cc -std=c11 "${flags[@]}" -c "runtime/$source.c" -o "$work/$source.o"
done
c++ -std=c++17 "${flags[@]}" -I"$work" -Iinterface -Iadapters -c tests/jit_panic.cpp -o "$work/host.o"
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o"
ar rcs "$work/libjit_panic_host.a" "$work/host.o"
"$coil" package --root src --root interface --root "$stdlib" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_panic_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_panic_host=$work/libjit_panic_host.a" \
    --link-arg="-L$work" --link-arg=-lpanic_values --link-arg=-lstdc++ --link-arg=-lgcc_s \
    testing/jit_panic.coil -o "$work/test"
LD_LIBRARY_PATH="$work${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$work/test" 2>"$work/log" || {
    cat "$work/log" >&2; exit 1
}
for site in retain write read; do
    [[ $(grep -cF "panic: $site failed" "$work/log") == 2 ]] || {
        cat "$work/log" >&2; exit 1
    }
done
