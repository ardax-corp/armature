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
set width 0
set language c
break jit_test_checkpoint
run
set $a = ((unsigned long *)&jit_test_addresses)[0]
set $local_a = ((unsigned long *)&jit_test_addresses)[1]
set $one_a = ((unsigned long *)&jit_test_addresses)[2]
set $last_a = ((unsigned long *)&jit_test_addresses)[3]
if *(long *)$one_a != 1 || *(long *)$last_a != 6
    quit 1
end
tbreak *$local_a
continue
echo BEGIN locals\n
info locals
echo END locals\n
if incoming != 42 || offset_value != -17 || saved_pc <= $a || saved_pc >= $local_a
    quit 1
end
if sizeof(recent) != 8 || (unsigned long)&recent != $last_a
    quit 1
end
if recent.value != incoming || recent.words[0] != 42 || recent.words[1] != 0
    quit 1
end
ptype recent
if sizeof(callback) != 8 || (unsigned long)callback != $a
    quit 1
end
ptype callback
stepi
echo BEGIN past entry\n
info locals
echo END past entry\n
continue
continue
set $b = ((unsigned long *)&jit_test_addresses)[0]
set $local_b = ((unsigned long *)&jit_test_addresses)[1]
set $one_b = ((unsigned long *)&jit_test_addresses)[2]
set $last_b = ((unsigned long *)&jit_test_addresses)[3]
if $a == $b || $one_a == $one_b || $last_a == $last_b
    quit 1
end
if *(long *)$one_a != 1 || *(long *)$last_a != 42 || *(long *)$one_b != 1 || *(long *)$last_b != 12
    quit 1
end
define inspect_images
    echo BEGIN symbols\n
    info symbol $a
    info symbol $local_a
    info symbol $one_a
    info symbol $last_a
    info symbol $b
    info symbol $local_b
    info symbol $one_b
    info symbol $last_b
    echo END symbols\n
    echo BEGIN lines\n
    info line *$a
    info line *$local_a
    info line *$b
    info line *$local_b
    echo END lines\n
end
inspect_images
continue
if *(long *)$one_b != 1 || *(long *)$last_b != 24
    quit 1
end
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
entry = re.findall(r"BEGIN locals\n(.*?)END locals\n", log, re.S)
past = re.findall(r"BEGIN past entry\n(.*?)END past entry\n", log, re.S)
assert len(entry) == len(past) == 1, log
assert "type = union Last {" in log, log
assert re.search(r"type = i64\s*\(\*\)\s*\(i64\)", log), log
for name in ("incoming", "saved_pc", "offset_value", "recent", "callback"):
    assert name + " = " in entry[0] and name + " = " not in past[0], log
groups = re.findall(r"BEGIN symbols\n(.*?)END symbols\n", log, re.S)
assert len(groups) == 3 and "exited normally" in log, log
live = ["armature_test_entry ", "armature_test_local ", "armature_test_one ", "armature_test_last "]
gone = ["No symbol matches "] * len(live)
for group, expected in zip(groups, [live + live, gone + live, gone + gone]):
    lines = group.splitlines()
    assert len(lines) == len(expected) and all(line.startswith(prefix) for line, prefix in zip(lines, expected)), lines
lookups = re.findall(r"BEGIN lines\n(.*?)END lines\n", log, re.S)
assert len(lookups) == 3, log
source = Path("examples/jit_debug.coil").read_text().splitlines()
expected = [next(i for i, line in enumerate(source, 1) if marker in line)
            for marker in ("let outer = Function::new", "let inner = Function::new")]
for stage, group in enumerate(lookups):
    lines = group.splitlines()
    assert len(lines) == 4, lines
    for i, line in enumerate(lines):
        if stage == 0 and i < 2:
            assert line.startswith(f"Line {expected[i]} ") and "jit_debug.coil" in line, line
        else:
            assert line.startswith("No line number information"), line
PYTHON
echo "GDB JIT code and data symbols, source lines, scoped locals and removal passed"
