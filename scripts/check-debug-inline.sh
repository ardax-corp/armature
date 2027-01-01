#!/usr/bin/env bash
# Verify nested inline frames, arguments and lexical scopes in a single physical leaf.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/debug-inline.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/debug_inline.coil -o "$work/emit"

cat > "$work/host.c" <<'C'
#include <stdint.h>
extern int64_t calculate_total(int64_t);
int main(void) {
    if (calculate_total(8) != 42) return 1;
    if (calculate_total(-6) != 0) return 2;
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
    "$dwarf" --verify "$obj"
    "$dwarf" --debug-info --debug-line "$obj" > "$work/$arch.meta"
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
import shutil
import subprocess
import sys

work = Path(sys.argv[1])
for file in sorted(work.glob("*.meta")):
    text = file.read_text()
    assert text.count("DW_TAG_inlined_subroutine") == 2, text
    assert text.count("DW_TAG_variable") == 8, text
    # Three abstract declarations and three concrete argument locations.
    assert text.count("DW_TAG_formal_parameter") == 6, text
    assert "scaled_sum" in text and "plus_seven" in text, text
    rows = [(int(pc, 16), int(line)) for pc, line in
            re.findall(r"^(0x\w+)\s+(\d+)\s+8\s+.*is_stmt(?! end_sequence)", text, re.M)]
    assert [line for _, line in rows] == [2, 4, 6, 7, 5, 3], text
    for block, start, end, line in zip(text.split("DW_TAG_inlined_subroutine")[1:], [1, 2], [5, 4], [3, 5]):
        def attr(name):
            value = re.search(rf"DW_AT_{name}\s+\((\w+)\)", block)
            assert value, block
            token = value[1]
            return int(token, 16 if token.startswith("0x") else 10)
        assert (attr("low_pc"), attr("high_pc")) == (rows[start][0], rows[end][0]), block
        assert (attr("call_line"), attr("call_column")) == (line, 15), block

    if file.stem == "x86_64":
        def inline_chain(tool):
            return subprocess.check_output([tool, "-e", str(file.with_suffix(".o")), "-i", "-f",
                                            hex(rows[3][0])], text=True).splitlines()

        llvm = inline_chain(os.getenv("LLVM_ADDR2LINE", "llvm-addr2line"))
        assert llvm[::2] == ["plus_seven", "scaled_sum", "calculate_total"], llvm
        frames = [llvm]
        # GNU binutils 2.44 may prefer the physical ELF symbol for the
        # innermost frame when an abstract origin has only DW_AT_name.
        # Inline names are source names, with no implied linkage name.
        gnu = shutil.which(os.getenv("ADDR2LINE", "addr2line"))
        if gnu:
            frames.append(inline_chain(gnu))
        for chain in frames:
            assert chain[2::2] == ["scaled_sum", "calculate_total"], chain
            for frame, line in zip(chain[1::2], [7, 5, 3]):
                assert f"debug_inline.coil:{line}" in frame, chain
PYTHON

cat >"$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
tbreak debug_inline.coil:7
run
bt 4
echo BEGIN inner args\n
info args
echo END args\n
echo BEGIN inner\n
info locals
echo END locals\n
up
echo BEGIN middle args\n
info args
echo END args\n
echo BEGIN middle\n
info locals
echo END locals\n
up
echo BEGIN outer\n
info locals
echo END locals\n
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
for level, (name, line) in enumerate([("plus_seven", 7), ("scaled_sum", 5), ("calculate_total", 3)]):
    assert re.search(rf"^#{level}\s+.*\b{name}\b.*debug_inline\.coil:{line}\b", log, re.M), log
assert re.search(r"^#3\s+.*\bmain\b", log, re.M), log
for frame, expected in [("inner", "part = 31"), ("middle", "adjustment = 5"), ("outer", "extra = 3")]:
    match = re.search(rf"BEGIN {frame}\n(.*?)END locals\n", log, re.S)
    assert match and match[1].strip() == expected, log
for frame, expected in [("inner", ["delta = 4", "tail = 3"]), ("middle", ["factor = 3"])]:
    match = re.search(rf"BEGIN {frame} args\n(.*?)END args\n", log, re.S)
    assert match and match[1].strip().splitlines() == expected, log
print("GDB recovered both inline frames, their call sites, arguments and locals")
PYTHON
