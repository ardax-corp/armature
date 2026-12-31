#!/usr/bin/env bash
# Inspect real allocator locations on Linux. GDB traces only its own native child.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/inspect-values.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/inspect_values.coil -o "$work/emit"

cat > "$work/host.c" <<'C'
#include <stdint.h>
extern double inspect_values(int64_t seed, double bias);
int main(void) {
    if (inspect_values(-20, 1.25) != -81.75) return 1;
    if (inspect_values(7, -0.5) != 1824.5) return 2;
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
    [[ $(grep -c 'Kind: S_BLOCK32' "$work/cv") == 3 ]]
    [[ $(grep -Ec 'Kind: S_(REGISTER|REGREL32)([[:space:]]|$)' "$work/cv") == 77 ]]
    grep -q 'Kind: S_REGREL32' "$work/cv"
    grep -q 'Kind: S_REGISTER' "$work/cv"
fi
for arch in "${targets[@]}"; do
    obj="$work/$arch.o"
    "$work/emit" "$arch" > "$obj"
    readelf --debug-dump=info "$obj" > "$work/info"
    python3 - "$work/info" <<'PYTHON'
from pathlib import Path
import sys

info = Path(sys.argv[1]).read_text()
variables = info.split("DW_TAG_variable")[1:]
for prefix in ("term_", "cost_"):
    items = [v for v in variables if prefix in v]
    assert len(items) == 36, (prefix, len(items))
    assert any("DW_OP_regx:" in v for v in items), prefix
    assert any("DW_OP_bregx:" in v for v in items), prefix
PYTHON
    if [[ $arch == x86_64 ]]; then
        cc -O2 "$work/host.c" "$obj" -o "$work/native"
        "$work/native"
    else
        "$arch-linux-gnu-gcc" -O2 -static "$work/host.c" "$obj" -o "$work/$arch"
        "qemu-$arch" "$work/$arch"
    fi
    echo "$arch mixed spill locations and executable results passed"
done

cat > "$work/check.gdb" <<'GDB'
set disable-randomization off
set pagination off
set width 0
set language c
tbreak inspect_values.coil:3
tbreak inspect_values.coil:4
run
echo BEGIN live\n
info locals
echo END live\n
continue
echo BEGIN result\n
info locals
echo END result\n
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

def variables(stage):
    group = re.search(rf"BEGIN {stage}\n(.*?)END {stage}\n", log, re.S)
    assert group, log
    return {name: float(value) for name, value in re.findall(r"^(\w+) = (\S+)$", group[1], re.M)}

expected = {"seed": -20, "bias": 1.25}
for i in range(1, 37):
    expected[f"term_{i}"] = i - 20
    expected[f"cost_{i}"] = i - 20 + 1.25
assert variables("live") == expected, log
assert variables("result") == {"combined": -81.75}, log
PYTHON
echo "GDB recovered all 74 live values and the return value at source breakpoints"
