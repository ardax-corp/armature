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
for arch in "${targets[@]}"; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" > "$obj"
    # LLVM reports childless DIEs with DW_CHILDREN_yes only as a warning.
    "$dwarf" --verify "$obj" 2>&1 | tee "$work/verify"
    if grep -q 'DW_CHILDREN_yes.*no children' "$work/verify"; then exit 1; fi
    "$dwarf" --debug-info --debug-line "$obj" > "$work/$arch.meta"
    # No external callee definitions are provided at link time.
    case "$arch" in
        x86_64)
            cc -O0 -g "$work/host.c" "$obj" -o "$work/native"
            "$work/native" ;;
        aarch64|riscv64)
            "$arch-linux-gnu-gcc" -O2 -static "$work/host.c" "$obj" -o "$work/$arch"
            "qemu-$arch" "$work/$arch" ;;
    esac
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
    assert "DW_TAG_variable" not in text, text
    rows = {}
    for pc, line in re.findall(r"^(0x\w+)\s+(\d+)\s+\d+\s+.*is_stmt(?! end_sequence)", text, re.M):
        rows.setdefault(int(line), pc)
    # Inspect both branches and each continuation. Each return drops
    # exactly one logical frame despite there being no physical call.
    for line in (13, 15, 9, 5):
        assert line in rows, (file, rows)
        frames = subprocess.check_output([tool, "-f", "-i", "-e", str(file.with_suffix(".o")),
                                          rows[line]], text=True).splitlines()
        expected = [("observed_score", 5 if line == 5 else 4)]
        if line != 5:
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
"${GDB:-gdb}" -nx -batch -x "$work/check.gdb" "$work/native" > "$work/log" 2>&1 || {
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
