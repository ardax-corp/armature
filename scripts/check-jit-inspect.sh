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
info address inspect_inner
if *(unsigned char *)&inspect_factor != 42
    quit 1
end
# Read GDB JIT interface v1's first entry while the mapping is live.
set $entry = ((unsigned long **)&__jit_debug_descriptor)[2]
set $start = $entry[2]
set $stop = $start + $entry[3]
GDB
printf 'dump binary memory %s $start $stop\n' "$work/image.elf" >>"$work/check.gdb"
cat >>"$work/check.gdb" <<'GDB'
maintenance info sections -all-objects .eh_frame
frame 1
echo BEGIN inline arguments\n
info args
echo END inline arguments\n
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
if (int)minimum != -32768 || (int)low_byte != 18 || (int)seed_byte != 42
    quit 1
end
if sizeof(low_byte) != 1 || sizeof(minimum) != 2 || sizeof(seed_byte) != 1
    quit 1
end
if sizeof(samples) != 16 || samples[0] != snapshot || samples[1] != seed
    quit 1
end
if seed != 42 || snapshot != 1042 || ((unsigned long)&snapshot & 15) != 0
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
# C debuggers can prefer the linkage spelling in a backtrace. Check the
# source name and private visibility in the exact ELF image registered.
"${LLVM_DWARFDUMP:-llvm-dwarfdump}" --debug-info "$work/image.elf" >"$work/info"
sed -n '/DW_AT_name[[:space:]]*("apply_factor")/,/DW_TAG_formal_parameter/p' "$work/info" >"$work/inner"
grep -Eq 'DW_AT_linkage_name[[:space:]]+\("inspect_inner"\)' "$work/inner" || { tail -42 "$work/info" >&2; exit 1; }
if grep -q 'DW_AT_external' "$work/inner"; then
    echo 'private function reported as external' >&2
    exit 1
fi
grep -Eq '^#0 .*probe ' "$work/log"
helper=$(grep -n 'let call = block.push' examples/jit_inspect.coil | cut -d: -f1)
inner=$(grep -n 'let forwarded = block.push' examples/jit_inspect.coil | cut -d: -f1)
outer=$(grep -n 'let nested = block.push' examples/jit_inspect.coil | cut -d: -f1)
grep -Eq "^#1 .*forward_probe .*jit_inspect.coil:$helper$" "$work/log"
grep -Eq "^#2 .*(inspect_inner|apply_factor) .*jit_inspect.coil:$inner$" "$work/log"
grep -Eq "^#3 .*inspect_outer .*jit_inspect.coil:$outer$" "$work/log"
grep -Eq '^#4 .*invoke_walk ' "$work/log"
grep -Fx 'snapshot = 1042' "$work/log"
grep -Fq 'Armature JIT example' "$work/log"
grep -Fq 'Compilation directory is .' "$work/log"
grep -Eq '^Source language is c[.]?$' "$work/log"
sed -n '/^BEGIN inline arguments$/,/^END inline arguments$/p' "$work/log" | grep -Fx 'forwarded_factor = 42'
sed -n '/^BEGIN arguments$/,/^END arguments$/p' "$work/log" | grep -Fx 'factor = 42'
# The helper's local belongs only to the innermost inline frame.
if sed -n '/^BEGIN physical caller$/,/^END physical caller$/p' "$work/log" | grep -Eq '^(input_value|factor|forwarded_factor) ='; then
    echo 'inline variable or formal argument listed as a physical local' >&2
    exit 1
fi
# Exclude the host executable and linked libraries from the CFI check.
grep -A1 "Object file: .*<in-memory@" "$work/log" | grep -q "[.]eh_frame .*HAS_CONTENTS"
grep -q 'JIT inspection and native stack walk passed' "$work/log"
grep -q 'exited normally' "$work/log"
echo "GDB suspended JIT caller locals and inline backtrace passed"
