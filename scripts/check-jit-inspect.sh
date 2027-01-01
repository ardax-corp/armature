#!/usr/bin/env bash
# Native Linux, with GDB tracing its own child. No debugger Python API required.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/jit-inspect.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
for source in runtime/linux_jit runtime/linux_frames runtime/linux_debug examples/jit_unwind_host; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -pthread -c "$source.c" -o "$work/${source##*/}.o"
done
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o" "$work/linux_debug.o"
ar rcs "$work/libjit_unwind_host.a" "$work/jit_unwind_host.o"
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_unwind_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_unwind_host=$work/libjit_unwind_host.a" \
    examples/jit_inspect.coil -o "$work/jit-inspect"

cat >"$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
break *probe
run
bt 5
maintenance info sections -all-objects .eh_frame
frame 1
info locals
if input_value != 42
    quit 1
end
frame 2
echo BEGIN arguments\n
info args
echo END arguments\n
if factor != 42
    quit 1
end
echo BEGIN physical caller\n
info locals
echo END physical caller\n
frame 3
info source
info locals
if seed != 42
    quit 1
end
GDB
for i in {1..32}; do
    cat >>"$work/check.gdb" <<GDB
if term_$i != $((42+i)) || cost_$i != $((42+i))
    quit 1
end
GDB
done
echo continue >>"$work/check.gdb"
"${GDB:-gdb}" -nx -batch -x "$work/check.gdb" "$work/jit-inspect" 2>&1 | tee "$work/log"
grep -Eq '^#0 .*probe ' "$work/log"
helper=$(grep -n 'let call = block.push' examples/jit_inspect.coil | cut -d: -f1)
inner=$(grep -n 'let forwarded = block.push' examples/jit_inspect.coil | cut -d: -f1)
outer=$(grep -n 'let nested = block.push' examples/jit_inspect.coil | cut -d: -f1)
grep -Eq "^#1 .*forward_probe .*jit_inspect.coil:$helper$" "$work/log"
grep -Eq "^#2 .*inspect_inner .*jit_inspect.coil:$inner$" "$work/log"
grep -Eq "^#3 .*inspect_outer .*jit_inspect.coil:$outer$" "$work/log"
grep -Eq '^#4 .*invoke_walk ' "$work/log"
grep -Fq 'Armature JIT example' "$work/log"
grep -Fq 'Compilation directory is .' "$work/log"
grep -Eq '^Source language is c[.]?$' "$work/log"
sed -n '/^BEGIN arguments$/,/^END arguments$/p' "$work/log" | grep -Fx 'factor = 42'
# The helper's local belongs only to the innermost inline frame.
if sed -n '/^BEGIN physical caller$/,/^END physical caller$/p' "$work/log" | grep -Eq '^(input_value|factor) ='; then
    echo 'inline variable or formal argument listed as a physical local' >&2
    exit 1
fi
# Exclude the host executable and linked libraries from the CFI check.
grep -A1 "Object file: .*<in-memory@" "$work/log" | grep -q "[.]eh_frame .*HAS_CONTENTS"
grep -q 'JIT inspection and native stack walk passed' "$work/log"
grep -q 'exited normally' "$work/log"
echo "GDB suspended JIT caller locals and inline backtrace passed"
