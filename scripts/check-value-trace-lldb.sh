#!/usr/bin/env bash
# Follow one variable through a linked object and two JIT images in LLDB.
# Runs natively on Linux and macOS.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/value-trace-lldb.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
roots=(--root testing --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off)
flags=(-std=c11 -O2 -Wall -Wextra -Werror -funwind-tables)
runtime=(linux_jit linux_frames linux_debug)
target=$(uname -m)
if [[ $(uname -s) == Darwin ]]; then
    runtime=(macos_jit macos_debug)
    target=${target/arm64/aarch64}-macos
fi
"${COIL:-coil}" package "${roots[@]}" testing/emit_value_trace.coil -o "$work/emit" &
emit=$!
for source in "${runtime[@]}"; do
    cc "${flags[@]}" -fPIC -pthread -c "runtime/$source.c" -o "$work/$source.o"
done
cc "${flags[@]}" -fPIC -DJIT -c tests/value_trace.c -o "$work/host.o"
ar rcs "$work/libtrace_host.a" "$work/host.o"
rm "$work/host.o"
ar rcs "$work/libarmature_jit.a" "$work"/*.o
"${COIL:-coil}" package "${roots[@]}" --allow-memory --allow-dload armature_jit --allow-dload trace_host \
    --link-static "armature_jit=$work/libarmature_jit.a" --link-static "trace_host=$work/libtrace_host.a" \
    testing/value_trace_jit.coil -o "$work/jit"
wait "$emit"
"$work/emit" "$target" >"$work/follow.o"
cc "${flags[@]}" tests/value_trace.c "$work/follow.o" -o "$work/object"
if [[ $(uname -s) == Darwin ]]; then
    # LLDB finds the object through the linker's debug map.
    nm -ap "$work/object" | grep "OSO.*/follow.o"
fi

for mode in object jit; do
    # LLDB reads JIT images on macOS only after this setting.
    VALUE_TRACE=$mode "${LLDB:-lldb}" --no-lldbinit --batch -o 'settings set plugin.jit-loader.gdb.enable on' \
        -o 'command script import testing/lldb_value_trace.py' "$work/$mode" </dev/null 2>&1 | tee "$work/log"
    grep -q "^LLDB followed one value .* ($mode)$" "$work/log"
done
