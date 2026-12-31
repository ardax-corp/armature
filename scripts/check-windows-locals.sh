#!/usr/bin/env bash
# Cross-compile and inspect AMD64 CodeView locals before and after PDB linking.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-locals.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
readobj=${LLVM_READOBJ:-llvm-readobj}
link=${LLD_LINK:-lld-link}
pdbutil=${LLVM_PDBUTIL:-llvm-pdbutil}
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_locals.coil -o "$work/emit"
"$work/emit" > "$work/leaf.obj"
"$readobj" --codeview --relocations "$work/leaf.obj" > "$work/coff"
"$link" /entry:local_entry /debug /nodefaultlib /subsystem:console \
    /out:"$work/leaf.exe" /pdb:"$work/leaf.pdb" "$work/leaf.obj"
test -s "$work/leaf.exe"
test -s "$work/leaf.pdb"
if command -v "$pdbutil" >/dev/null; then
    "$pdbutil" dump --symbols -l "$work/leaf.pdb" > "$work/pdb"
fi

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
obj = (work / "coff").read_text()
# One pair of relocations each for the procedure, three lexical blocks and lines.
for kind in ("SECREL", "SECTION"):
    assert obj.count("IMAGE_REL_AMD64_" + kind + " sum_fifth") == 5, obj
expected = """S_GPROC32 S_BLOCK32 S_REGISTER S_REGREL32 S_BLOCK32 S_REGISTER
              S_CONSTANT S_END S_BLOCK32 S_REGISTER S_END S_END S_END""".split()
assert re.findall(r"Kind: (S_\w+)", obj) == expected, obj
blocks = re.findall(r"Kind: S_BLOCK32[^}]*?CodeSize: (0x\w+)\s+CodeOffset: sum_fifth\+(0x\w+)", obj)
assert [(int(offset, 16), int(size, 16)) for size, offset in blocks] == [(0, 13), (8, 4), (12, 1)], obj
assert re.findall(r"LineNumberStart: (\d+)", obj) == ["2", "3", "4"], obj
for name, location in (("first", "RCX"), ("fifth", "RSP"), ("subtotal", "RAX"),
                       ("adjustment", "Value: -7"), ("result", "RAX")):
    assert re.search(r"Kind: S_\w+[^}]*" + location + r"[^}]*Name: " + name + r"\b", obj), obj
assert "Offset: 0x28" in obj and "windows_locals.coil" in obj

if (work / "pdb").exists():
    pdb = (work / "pdb").read_text()
    assert "windows_locals.coil" in pdb and "sum_fifth" in pdb, pdb
    assert "register = RCX" in pdb and "register = RSP, offset = 40" in pdb, pdb
    assert pdb.count("register = RAX") == 2 and "value = -7" in pdb, pdb
    # The linker fills parent/end symbol offsets. Follow them through the
    # two sibling scopes and check that every end belongs to its opener.
    records = re.findall(r"(?m)^\s*(\d+) \| (S_\w+).*(?=\n([^\n]*))", pdb)
    stack = []
    for pos, kind, detail in records:
        if kind in ("S_GPROC32", "S_BLOCK32"):
            parent, end = re.search(r"parent = (\d+), end = (\d+)", detail).groups()
            assert parent == (stack[-1][0] if stack else "0"), detail
            stack.append((pos, end))
        elif kind == "S_END":
            assert stack.pop()[1] == pos, pdb
    assert not stack and sum(kind == "S_BLOCK32" for _, kind, _ in records) == 3, pdb
    print("Linked PDB lexical scopes and variable locations passed")
PYTHON
echo "AMD64 CodeView local variables and PDB linking passed"
