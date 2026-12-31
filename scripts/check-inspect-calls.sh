#!/usr/bin/env bash
# Check variable locations through argument shuffles, calls and restores.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/inspect-calls.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/inspect_calls.coil -o "$work/emit"

cat > "$work/host.c" <<'C'
#include <assert.h>
#include <stdint.h>
typedef int64_t H;
typedef H (*Callback)(H, double, H, double, double);
extern double inspect_calls(H, double, H, double, Callback);
static int calls;

double direct_mix(H b, double y, H a, double x, H c, H d, H e, H f, H g, H h, H i) {
    assert(calls++ == 0 && a == 11 && b == -4 && x == 1.25 && y == 2.5);
    assert(c == b && d == a && e == b && f == a && g == b && h == a && i == b);
    return a * x + b * y;
}

static H indirect_mix(H b, double mix, H a, double y, double x) {
    assert(calls++ == 1 && a == 11 && b == -4 && x == 1.25 && y == 2.5 && mix == 3.75);
    return 4 * b - a;
}

int main(void) {
    assert(inspect_calls(11, 1.25, -4, 2.5, indirect_mix) == -12.5);
    return calls != 2;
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
        blocks = re.findall(r"Kind: S_BLOCK32[^}]*?CodeSize: (0x\w+)\s+CodeOffset: inspect_calls\+(0x\w+)", text)
        scopes = [(int(pc, 16), int(pc, 16) + int(size, 16)) for size, pc in blocks]
        rows = [(int(pc, 16), int(line)) for pc, line in
                re.findall(r"\+(0x\w+) \[\s+LineNumberStart: (\d+)", text)]
    else:
        blocks = re.findall(r"DW_TAG_lexical_block\s+DW_AT_low_pc\s+\((0x\w+)\)\s+DW_AT_high_pc\s+\((0x\w+)\)", text)
        scopes = [(int(a, 16), int(b, 16)) for a, b in blocks]
        rows = [(int(pc, 16), int(line)) for pc, line in
                re.findall(r"^(0x\w+)\s+(\d+)\s+6\s+.*is_stmt(?! end_sequence)", text, re.M)]
    assert [line for _, line in rows] == [2, 3, 4, 5], text
    starts = [pc for pc, _ in rows]
    # Each call is one source row and several contiguous scopes. Saved
    # values must be described relative to the temporary stack pointer.
    parts = text.split("Kind: S_BLOCK32" if file.stem.endswith("-windows") else "DW_TAG_lexical_block")[1:]
    saved = "S_REGREL32" if file.stem.endswith("-windows") else "DW_OP_bregx"
    assert len(parts) == len(scopes), text
    for i in range(2):
        first, end = starts[i:i+2]
        live = [(a, b, part) for (a, b), part in zip(scopes, parts) if first <= a < end]
        assert len(live) >= 2 and any(part.count(saved) >= 4+i for a, b, part in live), live
        cursor = first
        for a, b, part in live:
            assert a == cursor and a < b and a % stride == b % stride == 0, scopes
            for name in ("first", "second", "rate", "scale") + (("mix",) if i else ()):
                assert name in part, part
            cursor = b
        assert cursor == end, (scopes, rows)
    assert scopes[-2:] == [(start, start+stride) for start in starts[2:]], scopes
    print(file.stem, len(scopes), "scopes covering two calls and two markers")
    if file.stem == "x86_64":
        (work / "offsets").write_text(" ".join(map(str, starts)))
PYTHON

cat >"$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
tbreak inspect_calls.coil:2
run
set $base = (unsigned long)&inspect_calls
while (unsigned long)$pc - $base <= $last
    printf "BEGIN pc=%lu\n", (unsigned long)$pc - $base
    x/i $pc
    info locals
    echo END locals\n
    nexti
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
calls = []
inputs = dict(first=11, rate=1.25, second=-4, scale=2.5)
for pc, body in re.findall(r"BEGIN pc=(\d+)\n(.*?)END locals\n", log, re.S):
    pc = int(pc)
    pcs.append(pc)
    if re.search(r"\bcallq?\s", body):
        calls.append(pc)
    if pc < second:
        expected = inputs
    elif pc < marker:
        expected = dict(inputs, mix=3.75)
    elif pc == marker:
        expected = dict(delta=-27, mix=3.75)
    elif pc == last:
        expected = dict(answer=-12.5)
    else:
        expected = {}
    actual = {k: float(v) for k, v in re.findall(r"^(\w+) = (\S+)$", body, re.M)}
    assert actual == expected, (pc, actual, expected, body)
assert {start, second, marker, marker+1, last} <= set(pcs), log
assert len(calls) == 2 and start < calls[0] < second < calls[1] < marker, log
print("GDB verified caller locals before and after both calls at", len(pcs), "instructions")
PYTHON
