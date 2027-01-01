#!/usr/bin/env bash
# Check C++ linkage, source visibility and source-order arguments.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/debug-parameters.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/debug_parameters.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then
    targets+=(aarch64 riscv64 x86_64-macos aarch64-macos)
fi
dwarf=${LLVM_DWARFDUMP:-llvm-dwarfdump}
for arch in "${targets[@]}"; do
    "$work/emit" "$arch" >"$work/$arch.o"
    "$dwarf" --verify "$work/$arch.o"
    "$dwarf" --debug-info "$work/$arch.o" >"$work/$arch.meta"
done

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

for path in sorted(Path(sys.argv[1]).glob("*.meta")):
    text = path.read_text()
    _, body, private = text.split("DW_TAG_subprogram")
    head, first, second = body.split("DW_TAG_formal_parameter")
    private, moving = private.split("DW_TAG_formal_parameter")
    prefix = "_" if path.stem.endswith("-macos") else ""
    for record, name, symbol in [(head, "adjust", "_Z6adjustll"), (private, "identity", "_ZL8identityl")]:
        assert re.search(rf'DW_AT_name\s+\("{name}"\)', record), text
        assert re.search(rf'DW_AT_linkage_name\s+\("{prefix}{symbol}"\)', record), text
    assert re.search(r'DW_AT_external\s+\(true\)', head), text
    assert "DW_AT_external" not in private, text
    second, block = second.split("DW_TAG_lexical_block")
    _, local = block.split("DW_TAG_variable")
    for record, name in [(first, "input"), (second, "bias"), (local, "scale"), (moving, "value")]:
        assert re.search(rf'DW_AT_name\s+\("{name}"\)', record), text
        assert "DW_AT_type" in record, text
    assert "DW_OP_regx" in first and "DW_AT_const_value" in second, text
    # The second function starts at text+16. All entries are relative
    # to the unit base even though the producer supplies function offsets.
    ranges = [(int(lo, 16), int(hi, 16), op) for lo, hi, op in
              re.findall(r"\[(0x\w+), (0x\w+)\): (DW_OP_\w+)", moving)]
    if path.stem.startswith("x86_64"):
        assert ranges == [(16, 17, "DW_OP_regx"), (17, 20, "DW_OP_bregx"),
                          (20, 21, "DW_OP_regx")], moving
    else:
        assert ranges == [(16, 20, "DW_OP_regx"), (20, 28, "DW_OP_regx"),
                          (28, 32, "DW_OP_regx")], moving
PYTHON

cc -O0 -x c - -x none "$work/x86_64.o" -o "$work/run" <<'C'
extern long _Z6adjustll(long, long);
extern long _ZL8identityl(long);
int main(void) { return _Z6adjustll(42, 0) != 42 || _ZL8identityl(73) != 73; }
C
cat >"$work/inspect.gdb" <<'GDB'
set disable-randomization off
set pagination off
break adjust
break *_ZL8identityl
run
echo BEGIN ARGS\n
info args
echo BEGIN LOCALS\n
info locals
echo END LOCALS\n
continue
info args
stepi
stepi
if $rdi != 0
    quit 1
end
info args
stepi
info args
continue
GDB
"${GDB:-gdb}" -nx -batch -x "$work/inspect.gdb" "$work/run" >"$work/log" 2>&1 ||
    { cat "$work/log" >&2; exit 1; }
python3 - "$work/log" <<'PYTHON'
from pathlib import Path
import sys

log = Path(sys.argv[1]).read_text()
args, locals_ = log.split("BEGIN ARGS\n")[1].split("END LOCALS\n")[0].split("BEGIN LOCALS\n")
assert args.splitlines() == ["input = 42", "bias = 0"], log
assert locals_.splitlines() == ["scale = 1"], log
assert log.splitlines().count("value = 73") == 3, log
assert "exited normally" in log, log
PYTHON
echo "GDB resolved source names, separated arguments from locals and followed a spill and reload"
