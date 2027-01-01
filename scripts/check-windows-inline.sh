#!/usr/bin/env bash
# Verify nested CodeView call sites, lexical scopes and linked PDB line mappings.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-inline.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
readobj=${LLVM_READOBJ:-llvm-readobj}
link=${LLD_LINK:-lld-link}
pdbutil=${LLVM_PDBUTIL:-llvm-pdbutil}
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_inline.coil -o "$work/emit"
"$work/emit" > "$work/leaf.obj"
"$readobj" --codeview --relocations "$work/leaf.obj" > "$work/coff"
"$link" /entry:double_input /debug /nodefaultlib /subsystem:console \
    /out:"$work/leaf.exe" /pdb:"$work/leaf.pdb" "$work/leaf.obj"
test -s "$work/leaf.pdb"
if command -v "$pdbutil" >/dev/null; then
    "$pdbutil" dump --ids --symbols -l --il "$work/leaf.pdb" > "$work/pdb"
fi

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys
import shutil
import subprocess

work = Path(sys.argv[1])
obj = (work / "coff").read_text()
expected = """S_GPROC32 S_INLINESITE S_LOCAL S_DEFRANGE_REGISTER
              S_INLINESITE S_LOCAL S_DEFRANGE_REGISTER S_BLOCK32 S_REGISTER
              S_END S_INLINESITE_END S_INLINESITE_END S_END""".split()
assert re.findall(r"Kind: (S_\w+)", obj) == expected, obj
assert re.findall(r"IsParameter[^}]*VarName: (\w+)", obj) == ["original", "term"], obj
assert re.search(r"Kind: S_REGISTER[^}]*RAX[^}]*Name: part", obj), obj
ranges = re.findall(r"OffsetStart: double_input\+(0x\w+)[^}]*Range: (0x\w+)", obj)
assert [(int(at, 16), int(size, 16)) for at, size in ranges] == [(3, 15), (7, 7)], obj

# The physical line table shows the outer call. A nested call appears
# only in its parent's annotations, with its own body in a second site.
rows = re.findall(r"\+(0x\w+) \[\s+LineNumberStart: (\d+)", obj)
assert [(int(pc, 16), int(line)) for pc, line in rows] == [(0, 2), (3, 3), (18, 4)], obj
annotations = re.findall(r"BinaryAnnotations \[([^\]]*)\]", obj)
assert len(annotations) == 2, obj
for data, start, steps, columns in zip(annotations, [3, 7], [[4, 7], [3]], [[6, 20, 10], [6, 10]]):
    assert "ChangeCodeLength: 0x4" in data, obj
    changes = re.findall(r"CodeOffset: (0x\w+), LineOffset: (-?\d+)", data)
    assert [(int(at, 16), int(line)) for at, line in changes] == [(start, 0)] + [(step, 1) for step in steps], obj
    assert [int(c) for c in re.findall(r"ChangeColumnStart: (\d+)", data)] == columns, obj
bases = {"combine": 5, "accumulate": 8}
for name, line in bases.items():
    ident = re.search(r"FuncId \((0x\w+)\) \{[^}]*Name: " + name + r"\b", obj)
    assert ident, obj
    ref = rf"Inlinee: .*\({ident[1]}\)"
    assert re.search(ref + rf"[^}}]*windows_inline.coil[^}}]*SourceLineNum: {line}\b", obj), obj
    assert re.search(r"Kind: S_INLINESITE [^}]*" + ref, obj), obj

if (work / "pdb").exists():
    pdb = (work / "pdb").read_text()
    # Resolve the linked IPI indices independently of the object indices.
    for name, line in bases.items():
        ident = re.search(r"(0x\w+) \| LF_FUNC_ID .*\n\s*name = " + name + ",", pdb)
        assert ident, pdb
        assert re.search(rf"{ident[1]} \|\s*{line} \| .*windows_inline.coil", pdb), pdb
        assert re.search(rf"inlinee = {ident[1]} \({name}\)", pdb), pdb

    # llvm-pdbutil decodes cumulative function-relative PCs, including
    # the outer frame's call site and the resumption in its own body.
    assert [int(x, 16) for x in re.findall(r"code (0x\w+) \(", pdb)] == [3, 7, 14, 7, 10], pdb
    assert [int(x, 16) for x in re.findall(r"code end (0x\w+)", pdb)] == [18, 14], pdb

    # The linker must associate each end with the correct opening symbol.
    records = re.findall(r"(?m)^\s*(\d+) \| (S_\w+).*(?=\n([^\n]*))", pdb)
    stack = []
    for pos, kind, detail in records:
        if kind in ("S_GPROC32", "S_INLINESITE", "S_BLOCK32"):
            parent, end = re.search(r"parent = (\d+), end = (\d+)", detail).groups()
            assert parent == (stack[-1][0] if stack else "0"), detail
            stack.append((pos, end, kind))
        elif kind in ("S_END", "S_INLINESITE_END"):
            _, end, opener = stack.pop()
            assert pos == end and (opener == "S_INLINESITE") == (kind == "S_INLINESITE_END"), pdb
    assert not stack and sum(kind == "S_INLINESITE" for _, kind, _ in records) == 2, pdb
    assert "windows_inline.coil" in pdb and "double_input" in pdb, pdb
    print("Linked PDB inline call chains and source locations passed")

# Exercise the consumer as well as the raw record dumps. The entry
# function begins at RVA 0x1000 in this single-section executable.
symbolizer = shutil.which("llvm-symbolizer")
if symbolizer:
    expected = [
        [("double_input", 2)],
        [("combine", 5), ("double_input", 3)],
        [("accumulate", 8), ("combine", 6), ("double_input", 3)],
        [("accumulate", 9), ("combine", 6), ("double_input", 3)],
        [("combine", 7), ("double_input", 3)],
        [("double_input", 4)],
    ]
    addresses = [hex(0x1000 + n) for n in (0, 3, 7, 10, 14, 18)]
    trace = subprocess.check_output([symbolizer, "--obj=" + str(work / "leaf.exe"),
                                     "--relative-address", "--inlines", *addresses], text=True)
    frames = re.split(r"\n\s*\n", trace.strip())
    actual = [[(name, int(line)) for name, line in
               re.findall(r"(\w+)\n.*windows_inline.coil:(\d+):", frame)] for frame in frames]
    assert actual == expected, trace
    print("Symbolized all six statements across nested Windows frames")
PYTHON
echo "AMD64 CodeView inline sites and PDB linking passed"
