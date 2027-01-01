#!/usr/bin/env bash
# The library has the first PC, but main.c owns this compilation unit.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/debug-unit.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/debug_unit.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64 x86_64-macos aarch64-macos)
fi
dwarf=${LLVM_DWARFDUMP:-llvm-dwarfdump}
for arch in "${targets[@]}"; do
    "$work/emit" "$arch" >"$work/$arch.o"
    "$dwarf" --verify "$work/$arch.o"
    "$dwarf" --debug-info --debug-line "$work/$arch.o" >"$work/$arch.meta"
done

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

for path in sorted(Path(sys.argv[1]).glob("*.meta")):
    text = path.read_text()
    unit, helper, entry = text.split("DW_TAG_subprogram")
    for attr, expected in (("name", '"main.c"'), ("comp_dir", '"/project"'),
                           ("producer", '"example compiler"'), ("language", "DW_LANG_C99")):
        actual = re.search(rf"DW_AT_{attr}\s+\(([^)]+)\)", unit)
        assert actual and actual[1] == expected, text

    files = dict(re.findall(r'file_names\[\s*(\d+)\]:\s+name:\s+"([^"]+)"', text))
    assert files["1"] == "main.c", text
    rows = [(int(pc, 16), files[file], int(line), int(column))
            for pc, line, column, file in re.findall(
                r"^(0x\w+)\s+(\d+)\s+(\d+)\s+(\d+)\s+.*is_stmt(?! end_sequence)", text, re.M)]

    def start(body):
        return int(re.search(r"DW_AT_low_pc\s+\((0x\w+)\)", body)[1], 16)

    assert start(helper) < start(entry), text
    assert rows == [(start(helper), "library.c", 2, 5), (start(entry), "main.c", 7, 5)], text
PYTHON

# A bare line number should pick the main source without a language override.
cc "$work/x86_64.o" -o "$work/main"
"$work/main"
"${GDB:-gdb}" -nx -batch -ex 'set width 0' -ex 'break 7' -ex 'info source' \
    "$work/main" >"$work/log" 2>&1 || { cat "$work/log" >&2; exit 1; }
for expected in 'file main.c, line 7' 'Source language is c.' 'example compiler' '/project'; do
    grep -Fq "$expected" "$work/log" || { cat "$work/log" >&2; exit 1; }
done
echo "GDB selected main.c and read the compilation unit metadata"
