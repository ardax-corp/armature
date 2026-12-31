#!/usr/bin/env bash
# Inline two mapped callees and check both return paths of the nested callee.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/inline-graph.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/inline_graph.coil -o "$work/emit"

cat > "$work/host.c" <<'C'
#include <stdint.h>
extern int64_t observed_score(int64_t);
int main(void) {
    if (observed_score(2) != 93) return 1;
    if (observed_score(-4) != 9) return 2;
    if (observed_score(-1) != 6) return 3;
    return 0;
}
C

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64 x86_64-macos aarch64-macos)
fi
dwarf=${LLVM_DWARFDUMP:-llvm-dwarfdump}
for mode in lines watched statements; do
    options=()
    if [[ $mode == lines ]]; then options+=(--lines-only); fi
    if [[ $mode == statements ]]; then options+=(--statements); fi
    for arch in "${targets[@]}"; do
        obj="$work/$arch-$mode.o"
        "$work/emit" "$arch" "${options[@]}" > "$obj"
        # LLVM reports childless DIEs with DW_CHILDREN_yes only as a warning.
        "$dwarf" --verify "$obj" 2>&1 | tee "$work/verify"
        if grep -q 'DW_CHILDREN_yes.*no children' "$work/verify"; then exit 1; fi
        "$dwarf" --debug-info --debug-line "$obj" > "$work/$arch-$mode.meta"
        # No external callee definitions are provided at link time.
        case "$arch" in
            x86_64)
                cc -O0 -g "$work/host.c" "$obj" -o "$work/$mode"
                "$work/$mode" ;;
            aarch64|riscv64)
                "$arch-linux-gnu-gcc" -O2 -static "$work/host.c" "$obj" -o "$work/$arch"
                "qemu-$arch" "$work/$arch" ;;
        esac
    done
done

python3 - "$work" <<'PYTHON'
from pathlib import Path
import os
import re
import subprocess
import sys

tool = os.getenv("LLVM_ADDR2LINE", "llvm-addr2line")
for file in sorted(Path(sys.argv[1]).glob("*.meta")):
    text = file.read_text()
    assert text.count("DW_TAG_inlined_subroutine") >= 2, text
    ranges = file.stem.endswith("-statements")
    if not file.stem.endswith("-lines"):
        assert text.count("DW_TAG_variable") == 7 + ranges, text
        assert text.count("DW_TAG_lexical_block") == 5 + ranges, text
    else:
        assert "DW_TAG_variable" not in text, text
    rows = {}
    for pc, line in re.findall(r"^(0x\w+)\s+(\d+)\s+\d+\s+.*is_stmt(?! end_sequence)", text, re.M):
        rows.setdefault(int(line), pc)
    if not file.stem.endswith("-lines"):
        stride = 1 if file.stem.startswith("x86_64") else 4
        blocks = re.findall(r"DW_TAG_lexical_block\s+DW_AT_low_pc\s+\((0x\w+)\)\s+DW_AT_high_pc\s+\((0x\w+)\)", text)
        stops = {int(start, 16): int(end, 16) for start, end in blocks}
        assert len(stops) == 5 + ranges, stops
        for line in ([11] if ranges else []) + [15, 13, 9, 5, 6]:
            pc = int(rows[line], 16)
            assert pc in stops, (rows, stops)
            size = stops[pc] - pc
            assert size % stride == 0 and size >= stride, stops
            # The comparison emits instructions. The increment can fold
            # into the following add, leaving just the start marker.
            if ranges and line == 11:
                assert size > stride, (file, line, stops)
            elif not ranges or line < 11:
                assert size == stride, (file, line, stops)
        if file.stem == "x86_64-watched":
            with (file.parent / "stops").open("w") as out:
                for line in (15, 13, 9, 5, 6):
                    print(line, rows[line], file=out)
        if file.stem == "x86_64-statements":
            with (file.parent / "ranges").open("w") as out:
                for line, name, value in [(11, "scaled", 9), (15, "square", 81), (13, "magnitude", 9)]:
                    start = int(rows[line], 16)
                    print(start, stops[start], name, value, file=out)
    # Inspect both branches and each continuation. Each return drops
    # exactly one logical frame despite there being no physical call.
    for line in (13, 15, 9, 5, 6):
        assert line in rows, (file, rows)
        frames = subprocess.check_output([tool, "-f", "-i", "-e", str(file.with_suffix(".o")),
                                          rows[line]], text=True).splitlines()
        expected = [("observed_score", line if line in (5, 6) else 4)]
        if line not in (5, 6):
            expected.insert(0, ("scaled_score", 9 if line == 9 else 8))
        if line in (13, 15):
            expected.insert(0, ("adjust_score", line))
        assert len(frames) == 2 * len(expected), (file, frames)
        for i, (name, number) in enumerate(expected):
            assert frames[i*2].lstrip("_") == name, (file, frames)
            assert f"inline_graph.coil:{number}" in frames[i*2+1], (file, frames)
    print(file.stem, "inline chains and continuations passed")
PYTHON

cat >"$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
tbreak inline_graph.coil:15
tbreak inline_graph.coil:13
run
echo BEGIN square\n
bt 4
echo END trace\n
continue
echo BEGIN negative\n
bt 4
echo END trace\n
continue
GDB
"${GDB:-gdb}" -nx -batch -x "$work/check.gdb" "$work/lines" > "$work/log" 2>&1 || {
    cat "$work/log" >&2
    exit 1
}
python3 - "$work/log" <<'PYTHON'
from pathlib import Path
import re
import sys

log = Path(sys.argv[1]).read_text()
assert "exited normally" in log, log
for branch, line in (("square", 15), ("negative", 13)):
    trace = re.search(rf"BEGIN {branch}\n(.*?)END trace\n", log, re.S)
    assert trace, log
    calls = [("adjust_score", line), ("scaled_score", 8), ("observed_score", 4)]
    for level, (name, source) in enumerate(calls):
        assert re.search(rf"^#{level}\s+.*\b{name}\b.*inline_graph\.coil:{source}\b", trace[1], re.M), log
    assert re.search(r"^#3\s+.*\bmain\b", trace[1], re.M), log
print("GDB verified both nested paths of the inlined graph")
PYTHON

cat >"$work/locals.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
GDB
# One source line can include several statement PCs. Select the row carrying
# each one-instruction watch rather than also stopping on the return branch.
while read -r line offset; do
    cat >>"$work/locals.gdb" <<GDB
break *observed_score+$offset
commands
silent
echo BEGIN $line\\n
bt 4
info locals
echo END stop\\n
continue
end
GDB
done < "$work/stops"
echo run >>"$work/locals.gdb"
"${GDB:-gdb}" -nx -batch -x "$work/locals.gdb" "$work/watched" > "$work/locals" 2>&1 || {
    cat "$work/locals" >&2
    exit 1
}
python3 - "$work/locals" <<'PYTHON'
from pathlib import Path
import re
import sys

log = Path(sys.argv[1]).read_text()
assert "exited normally" in log, log
expected = []
for original in (2, -4, -1):
    value = original + 1
    scaled = value * 3
    if scaled < 0:
        expected.append((13, "adjust_score", dict(magnitude=-scaled)))
        score = -scaled + 7
    else:
        expected.append((15, "adjust_score", dict(square=scaled * scaled)))
        score = scaled * scaled + 7
    adjusted = score + value
    expected += [
        (9, "scaled_score", dict(input=value, score=score)),
        (5, "observed_score", dict(original=original, adjusted=adjusted)),
        (6, "observed_score", dict(total=original + adjusted)),
    ]
stops = re.findall(r"BEGIN (\d+)\n(.*?)END stop\n", log, re.S)
assert len(stops) == len(expected), log
for (line, body), (number, frame, values) in zip(stops, expected):
    assert int(line) == number, log
    assert re.search(rf"^#0\s+.*\b{frame}\b.*inline_graph\.coil:{number}\b", body, re.M), body
    # Exact sets catch both stale callee names and lost live-through values.
    actual = {k: int(v) for k, v in re.findall(r"^(\w+) = (.+)$", body, re.M)}
    assert values == actual, (body, values)
print("GDB verified both nested branches, caller continuations and final results")
PYTHON

# The first two inputs exercise both inlined branches. Inspect every PC
# through each interval, including its exclusive endpoint.
python3 - "$work" <<'PYTHON'
from pathlib import Path
import os
import re
import subprocess
import sys

work = Path(sys.argv[1])
commands = ["set disable-randomization off", "set pagination off", "set width 0", "set language c"]
ranges = {}
for row in (work / "ranges").read_text().splitlines():
    start, end, name, value = row.split()
    commands += [f"tbreak *observed_score+{start}", "continue" if ranges else "run",
                 "set $base = (unsigned long)&observed_score",
                 f"while (unsigned long)$pc - $base < {end}",
                 f'printf "BEGIN {name} pc=%lu\\n", (unsigned long)$pc - $base',
                 "bt 1", "info locals", r"echo END step\n", "stepi", "end",
                 f'printf "BEGIN {name} pc=%lu\\n", (unsigned long)$pc - $base',
                 "info locals", r"echo END step\n"]
    ranges[name] = int(start), int(end), int(value)
commands.append("continue")
script = work / "ranges.gdb"
script.write_text("\n".join(commands) + "\n")
run = subprocess.run([os.getenv("GDB", "gdb"), "-nx", "-batch", "-x", str(script),
                      str(work / "statements")], text=True, stdout=subprocess.PIPE,
                     stderr=subprocess.STDOUT, timeout=30)
log = run.stdout
assert run.returncode == 0 and "exited normally" in log, log
for name, (start, end, value) in ranges.items():
    steps = re.findall(rf"BEGIN {name} pc=(\d+)\n(.*?)END step\n", log, re.S)
    pcs = [int(pc) for pc, _ in steps]
    assert pcs[0] == start and pcs[-1] == end, log
    if name == "scaled":
        assert len(set(pcs)) >= 3, log
    for pc, body in steps:
        actual = dict(re.findall(r"^(\w+) = (.+)$", body, re.M))
        if int(pc) < end:
            assert "adjust_score" in body and actual == {name: str(value)}, log
        else:
            assert not actual, log
    print("GDB verified inlined", name, "across instruction steps and at scope exit")
PYTHON
