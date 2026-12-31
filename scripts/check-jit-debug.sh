#!/usr/bin/env bash
# Native Linux, with GDB tracing its own child. No debugger Python API required.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/jit-debug.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
for source in runtime/linux_jit runtime/linux_frames runtime/linux_debug examples/jit_debug_host; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -pthread -c "$source.c" -o "$work/${source##*/}.o"
done
ar rcs "$work/libarmature_jit.a" "$work/linux_jit.o" "$work/linux_frames.o" "$work/linux_debug.o"
ar rcs "$work/libjit_debug_host.a" "$work/jit_debug_host.o"
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --allow-dload jit_debug_host \
    --link-static "armature_jit=$work/libarmature_jit.a" \
    --link-static "jit_debug_host=$work/libjit_debug_host.a" \
    examples/jit_debug.coil -o "$work/jit-debug"

cat >"$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set language c
break jit_test_checkpoint
run
set $a = ((unsigned long *)&jit_test_addresses)[0]
set $local_a = ((unsigned long *)&jit_test_addresses)[1]
continue
set $b = ((unsigned long *)&jit_test_addresses)[0]
set $local_b = ((unsigned long *)&jit_test_addresses)[1]
if $a == $b
    quit 1
end
define inspect_images
    echo BEGIN symbols\n
    info symbol $a
    info symbol $local_a
    info symbol $b
    info symbol $local_b
    echo END symbols\n
end
inspect_images
continue
inspect_images
continue
inspect_images
continue
GDB
"${GDB:-gdb}" -nx -batch -x "$work/check.gdb" "$work/jit-debug" 2>&1 | tee "$work/log"
python3 - "$work/log" <<'PYTHON'
from pathlib import Path
import re
import sys

log = Path(sys.argv[1]).read_text()
groups = re.findall(r"BEGIN symbols\n(.*?)END symbols\n", log, re.S)
assert len(groups) == 3 and "exited normally" in log, log
live = ["armature_test_entry ", "armature_test_local "]
gone = ["No symbol matches "] * 2
for group, expected in zip(groups, [live + live, gone + live, gone + gone]):
    lines = group.splitlines()
    assert len(lines) == 4 and all(line.startswith(prefix) for line, prefix in zip(lines, expected)), lines
PYTHON
echo "GDB JIT registration and removal passed"
