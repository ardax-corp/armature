#!/usr/bin/env bash
# Inspect two live JIT images in LLDB. Runs natively on Linux and macOS.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/jit-lldb.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
runtime=(runtime/linux_jit runtime/linux_frames runtime/linux_debug)
if [[ $(uname -s) == Darwin ]]; then runtime=(runtime/macos_jit runtime/macos_debug); fi
for source in "${runtime[@]}" examples/jit_debug_host; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -pthread -funwind-tables -c "$source.c" -o "$work/${source##*/}.o"
done
ar rcs "$work/libjit_debug_host.a" "$work/jit_debug_host.o"
rm "$work/jit_debug_host.o"
ar rcs "$work/libarmature_jit.a" "$work"/*.o
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_debug_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_debug_host=$work/libjit_debug_host.a" \
    examples/jit_debug.coil -o "$work/jit-debug"
# LLDB reads JIT images on macOS only after this setting.
"${LLDB:-lldb}" --no-lldbinit --batch -o 'settings set plugin.jit-loader.gdb.enable on' \
    -o 'command script import testing/lldb_jit.py' "$work/jit-debug" </dev/null 2>&1 | tee "$work/log"
grep -q 'caller frames and removal passed$' "$work/log"
