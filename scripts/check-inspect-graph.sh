#!/usr/bin/env bash
# Compare each stop at the loop header with the preceding backedge in GDB.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/inspect-graph.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/inspect_graph.coil -o "$work/emit"

cat > "$work/host.c" <<'C'
#include <stdint.h>
extern double inspect_graph(int64_t count, double bias);
int main(void) {
    if (inspect_graph(6, 1.25) != 13.25) return 1;
    if (inspect_graph(0, -2.5) != -2.5) return 2;
    if (inspect_graph(-1, 3.5) != 3.5) return 3;
    if (inspect_graph(10, -2.5) != 85.5) return 4;
    return 0;
}
C

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64)
    for arch in x86_64-macos aarch64-macos; do
        "$work/emit" "$arch" > "$work/$arch.o"
        "${LLVM_DWARFDUMP:-llvm-dwarfdump}" --verify "$work/$arch.o"
    done
    "$work/emit" x86_64-windows > "$work/win.obj"
    "${LLVM_READOBJ:-llvm-readobj}" --codeview --unwind "$work/win.obj" > "$work/cv"
    grep -q 'SET_FPREG.*RBP' "$work/cv"
    grep -q 'PUSH_NONVOL.*RBP' "$work/cv"
    [[ $(grep -c 'Kind: S_BLOCK32' "$work/cv") == 4 ]]
    [[ $(grep -Ec 'Kind: S_(REGISTER|REGREL32)([[:space:]]|$)' "$work/cv") == 11 ]]
fi
for arch in "${targets[@]}"; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" > "$obj"
    readelf --debug-dump=info "$obj" > "$work/info"
    [[ $(grep -c DW_TAG_lexical_block "$work/info") == 4 ]]
    [[ $(grep -c DW_TAG_variable "$work/info") == 11 ]]
    if [[ $arch == x86_64 ]]; then
        cc -O2 "$work/host.c" "$obj" -o "$work/native"
        "$work/native"
    else
        "$arch-linux-gnu-gcc" -O2 -static "$work/host.c" "$obj" -o "$work/$arch"
        "qemu-$arch" "$work/$arch"
    fi
    echo "$arch loop inspection scopes and executable results passed"
done

cat > "$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
GDB
for line in 2 3 4 5; do
    cat >> "$work/check.gdb" <<GDB
break inspect_graph.coil:$line
commands
silent
echo BEGIN $line\\n
info locals
echo END locals\\n
continue
end
GDB
done
echo run >> "$work/check.gdb"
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
actual = []
for line, body in re.findall(r"BEGIN (\d+)\n(.*?)END locals\n", log, re.S):
    values = {k: float(v) for k, v in re.findall(r"^(\w+) = (\S+)$", body, re.M)}
    actual.append((int(line), values))
expected = []
for count, bias in ((6, 1.25), (0, -2.5), (-1, 3.5), (10, -2.5)):
    expected.append((2, dict(count=count, bias=bias)))
    n, a, b, total = count, 0, 1, bias
    while True:
        expected.append((3, dict(remaining=n, current=a, following=b, total=total)))
        if n <= 0:
            break
        n, a, b, total = n - 1, b, a + b, total + a
        expected.append((4, dict(left=n, next_value=a, pair_sum=b, subtotal=total)))
    expected.append((5, dict(answer=total)))
assert actual == expected, log
print(f"GDB verified {len(actual)} source stops, including each backedge and next header")
PYTHON
