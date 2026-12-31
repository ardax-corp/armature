#!/usr/bin/env bash
# Check statement ranges against object metadata, then single-step a native call.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/inspect-statements.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/inspect_statements.coil -o "$work/emit"

cat > "$work/host.c" <<'C'
#include <stdint.h>
extern double inspect_statements(int64_t seed, double rate);
int main(void) {
    if (inspect_statements(7, 1.25) != 55.625) return 1;
    if (inspect_statements(-4, -0.5) != 0.5) return 2;
    return 0;
}
C

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64 x86_64-macos aarch64-macos x86_64-windows)
fi
dwarf=${LLVM_DWARFDUMP:-llvm-dwarfdump}
for arch in "${targets[@]}"; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" > "$obj"
    if [[ $arch == x86_64-windows ]]; then
        "${LLVM_READOBJ:-llvm-readobj}" --codeview --unwind "$obj" > "$work/$arch.meta"
        grep -q 'SET_FPREG.*RBP' "$work/$arch.meta"
    else
        "$dwarf" --verify "$obj" > /dev/null
        "$dwarf" --debug-info --debug-line "$obj" > "$work/$arch.meta"
    fi
    case "$arch" in
        x86_64)
            cc -O2 "$work/host.c" "$obj" -o "$work/native"
            "$work/native" ;;
        aarch64|riscv64)
            "$arch-linux-gnu-gcc" -O2 -static "$work/host.c" "$obj" -o "$work/$arch"
            "qemu-$arch" "$work/$arch" ;;
    esac
done

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
for file in sorted(work.glob("*.meta")):
    text = file.read_text()
    stride = 1 if file.stem.startswith("x86_64") else 4
    if file.stem.endswith("-windows"):
        blocks = re.findall(r"Kind: S_BLOCK32[^}]*?CodeSize: (0x\w+)\s+CodeOffset: inspect_statements\+(0x\w+)", text)
        scopes = [(int(pc, 16), int(pc, 16) + int(size, 16)) for size, pc in blocks]
        rows = [(int(pc, 16), int(line)) for pc, line in
                re.findall(r"\+(0x\w+) \[\s+LineNumberStart: (\d+)", text)]
    else:
        blocks = re.findall(r"DW_TAG_lexical_block\s+DW_AT_low_pc\s+\((0x\w+)\)\s+DW_AT_high_pc\s+\((0x\w+)\)", text)
        scopes = [(int(a, 16), int(b, 16)) for a, b in blocks]
        rows = [(int(pc, 16), int(line)) for pc, line in
                re.findall(r"^(0x\w+)\s+(\d+)\s+6\s+.*is_stmt(?! end_sequence)", text, re.M)]
    assert len(scopes) == 4 and rows == [(a, i+2) for i, (a, _) in enumerate(scopes)], text
    for i, (a, b) in enumerate(scopes):
        assert a % stride == b % stride == 0
        if i < 2:
            assert b - a > stride and b == scopes[i+1][0], scopes
        else:
            assert b - a == stride, scopes
    assert scopes[2][1] < scopes[3][0]
    print(file.stem, "statement and marker ranges", scopes)
    if file.stem == "x86_64":
        # The only definition in the image starts at section offset zero.
        (work / "offsets").write_text(" ".join(str(a) for a, _ in scopes))
PYTHON

cat >"$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
tbreak inspect_statements.coil:2
run
set $base = (unsigned long)&inspect_statements
while (unsigned long)$pc - $base <= $last
    printf "BEGIN pc=%lu\n", (unsigned long)$pc - $base
    info locals
    echo END locals\n
    stepi
end
continue
GDB
"${GDB:-gdb}" -nx -batch -ex "set \$last = $(awk '{print $4}' "$work/offsets")" \
    -x "$work/check.gdb" "$work/native" > "$work/log" 2>&1 || {
    cat "$work/log" >&2
    exit 1
}
python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
log = (work / "log").read_text()
assert "exited normally" in log, log
start, second, marker, last = map(int, (work / "offsets").read_text().split())
pcs = []
for pc, body in re.findall(r"BEGIN pc=(\d+)\n(.*?)END locals\n", log, re.S):
    pc = int(pc)
    pcs.append(pc)
    if pc < second:
        expected = dict(seed=7, rate=1.25)
    elif pc < marker:
        expected = dict(units=21, square=1.5625)
    elif pc == marker:
        expected = dict(penalty=33.0625)
    elif pc == last:
        expected = dict(result=55.625)
    else:
        expected = {}
    actual = {k: float(v) for k, v in re.findall(r"^(\w+) = (\S+)$", body, re.M)}
    assert actual == expected, (pc, actual, expected, log)
assert {start, start+1, second, second+1, marker, marker+1, last} <= set(pcs), log
print("GDB confirmed local values at all", len(pcs), "instruction stops")
PYTHON
