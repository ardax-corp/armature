#!/usr/bin/env bash
# Verify nested CodeView call sites, lexical scopes and linked PDB line mappings.
set -euo pipefail
if [[ $# != 0 && ( $# != 2 || $1 != --export-object || -z ${2:-} ) ]]; then
    echo "usage: $0 [--export-object PATH]" >&2
    exit 2
fi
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
    "$pdbutil" dump --ids --types --symbols -l --il "$work/leaf.pdb" > "$work/pdb"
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
              S_INLINESITE S_LOCAL S_DEFRANGE_REGISTER S_LOCAL S_DEFRANGE_REGISTER
              S_INLINESITE_END S_INLINESITE_END S_END""".split()
assert re.findall(r"Kind: (S_\w+)", obj) == expected, obj
assert re.findall(r"IsParameter[^}]*VarName: (\w+)", obj) == ["original", "term"], obj
assert re.search(r"VarName: part\b[^}]*\}[^}]*Kind: S_DEFRANGE_REGISTER [^}]*RAX", obj), obj
ranges = re.findall(r"OffsetStart: double_input\+(0x\w+)[^}]*Range: (0x\w+)", obj)
assert [(int(at, 16), int(size, 16)) for at, size in ranges] == [(3, 15), (7, 7), (10, 4)], obj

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
# Both inlinees have a binary I64 signature, distinct from the unary
# physical procedure. Follow each type reference in the object itself.
def object_type(index, count):
    record = re.search(r"Procedure \(" + index + r"\) \{([^}]*)\}", obj)
    assert record and "LF_PROCEDURE" in record[1] and f"NumParameters: {count}" in record[1], obj
    assert re.search(r"ReturnType: .*\(0x76\)", record[1]), obj
    args = re.search(r"ArgListType: .*\((0x\w+)\)", record[1])
    assert args, obj
    params = re.search(r"ArgList \(" + args[1] + r"\) \{([^}]*)\}", obj)
    assert params and "LF_ARGLIST" in params[1] and f"NumArgs: {count}" in params[1], obj
    assert len(re.findall(r"ArgType: .*\(0x76\)", params[1])) == count, obj

physical = re.search(r"Kind: S_GPROC32[^}]*FunctionType: .*\((0x\w+)\)", obj)
assert physical, obj
object_type(physical[1], 1)
inline_types = set()
bases = {"combine": 5, "accumulate": 8}
for name, line in bases.items():
    ident = re.search(r"FuncId \((0x\w+)\) \{[^}]*Name: " + name + r"\b", obj)
    assert ident, obj
    proc = re.search(r"FunctionType: .*\((0x\w+)\)", ident[0])
    assert proc, obj
    inline_types.add(proc[1])
    ref = rf"Inlinee: .*\({ident[1]}\)"
    assert re.search(ref + rf"[^}}]*windows_inline.coil[^}}]*SourceLineNum: {line}\b", obj), obj
    assert re.search(r"Kind: S_INLINESITE [^}]*" + ref, obj), obj

assert len(inline_types) == 1, obj
object_type(inline_types.pop(), 2)

if (work / "pdb").exists():
    pdb = (work / "pdb").read_text()
    # The linker separates function IDs and types into IPI and TPI streams.
    # Resolve both independently of the object indices.
    def linked_type(index, count):
        sig = re.search(index + r" \| LF_PROCEDURE .*\n.*return type = 0x0*76 .*# args = "
                        + str(count) + r", param list = (0x\w+)", pdb)
        assert sig, pdb
        assert re.search(sig[1] + r" \| LF_ARGLIST .*(?:\n\s*0x0*76 .*){" + str(count) + "}", pdb), pdb

    physical = re.search(r"S_GPROC32 .*`double_input`\n.*\n\s*type = `(0x\w+)\b", pdb)
    assert physical, pdb
    linked_type(physical[1], 1)
    inline_types = set()
    for name, line in bases.items():
        ident = re.search(r"(0x\w+) \| LF_FUNC_ID .*\n\s*name = " + name + r", type = (0x\w+)", pdb)
        assert ident, pdb
        inline_types.add(ident[2])
        assert re.search(rf"{ident[1]} \|\s*{line} \| .*windows_inline.coil", pdb), pdb
        assert re.search(rf"inlinee = {ident[1]} \({name}\)", pdb), pdb

    assert len(inline_types) == 1, pdb
    linked_type(inline_types.pop(), 2)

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
if [[ $# == 2 ]]; then
    cp -- "$work/leaf.obj" "$2"
fi
echo "AMD64 CodeView inline sites, function types and PDB linking passed"
