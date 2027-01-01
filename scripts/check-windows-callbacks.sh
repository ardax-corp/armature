#!/usr/bin/env bash
# Follow typed callback references independently in the input COFF and linked PDB.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-callbacks.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_callbacks.coil -o "$work/emit"
"$work/emit" > "$work/callbacks.obj"
"${LLVM_READOBJ:-llvm-readobj}" --codeview "$work/callbacks.obj" > "$work/coff"
"${LLD_LINK:-lld-link}" /dll /noentry /export:select_callback /debug:full /nodefaultlib \
    /out:"$work/callbacks.dll" /pdb:"$work/callbacks.pdb" "$work/callbacks.obj"
"${LLVM_PDBUTIL:-llvm-pdbutil}" dump --types --symbols "$work/callbacks.pdb" > "$work/pdb"

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
# Normalize the two LLVM dumps to a type graph. PDB linking may renumber
# every type, so start the walk at the physical procedure in each file.
def check(procedure, locations, pointers, signatures, lists, arrays):
    def signature(index):
        result, count, args = signatures[index]
        assert len(lists[args]) == count
        return result, lists[args]

    result, (score, report, sample, buffer) = signature(procedure)
    assert result == score and pointers[sample] == 0x73
    samples = pointers[buffer]
    # This byte length needs a numeric leaf, even though the count fits inline.
    assert arrays[samples] == (32768, 0x23, 0x73)
    assert signature(pointers[score]) == (0x76, [sample, 0x41])
    # A variadic argument list ends with T_NOTYPE, included in the count.
    assert signature(pointers[report]) == (3, [0x75, 0])
    assert locations == {"score": (score, "RCX"), "report": (report, "RDX"),
                         "sample": (sample, "R8"), "buffer": (buffer, "R9"),
                         "selected": (score, "RAX"), "samples": (samples, "R9", 0)}, locations


def coff(text):
    def field(body, name):
        return int(re.search(name + r": .*?(0x\w+)\)?$", body, re.M)[1], 16)

    pointers, signatures, lists, arrays = {}, {}, {}, {}
    for kind, index, body in re.findall(r"(Pointer|Procedure|ArgList|Array) \((0x\w+)\) \{([^}]*)\}", text):
        key = int(index, 16)
        if kind == "Pointer":
            assert "PtrType: Near64" in body and "PtrMode: Pointer" in body and "SizeOf: 8" in body
            pointers[key] = field(body, "PointeeType")
        elif kind == "Array":
            size = int(re.search(r"SizeOf: (\d+)", body)[1])
            arrays[key] = size, field(body, "IndexType"), field(body, "ElementType")
        elif kind == "Procedure":
            assert "CallingConvention: NearC" in body
            count = int(re.search(r"NumParameters: (\d+)", body)[1])
            signatures[key] = field(body, "ReturnType"), count, field(body, "ArgListType")
        else:
            lists[key] = [int(x, 16) for x in re.findall(r"ArgType: .*?(0x\w+)\)?$", body, re.M)]
    proc = re.search(r"Kind: S_GPROC32[^}]*DisplayName: select_callback", text)[0]
    locations = {}
    for body, reg in re.findall(r"(Kind: S_LOCAL[^}]+)\}\s*\w+ \{\s*Kind: S_DEFRANGE_REGISTER\b[^}]*Register: (\w+)", text):
        assert "IsParameter" in body
        locations[re.search(r"VarName: (\w+)", body)[1]] = field(body, "Type"), reg
    selected = re.search(r"Kind: S_REGISTER[^}]*Name: selected", text)[0]
    locations["selected"] = field(selected, "Type"), re.search(r"(?:Seg|Register): (\w+)", selected)[1]
    view = re.search(r"Kind: S_REGREL32[^}]*VarName: samples", text)[0]
    offset = int(re.search(r"Offset: (\w+)", view)[1], 0)
    locations["samples"] = field(view, "Type"), re.search(r"Register: (\w+)", view)[1], offset
    check(field(proc, "FunctionType"), locations, pointers, signatures, lists, arrays)


def pdb(text):
    pointers, signatures, lists, arrays = {}, {}, {}, {}
    for index, kind, body in re.findall(r"(?m)^\s*(0x\w+) \| LF_(\w+) .*\n((?:[ \t]{6,}.*\n)*)", text):
        key = int(index, 16)
        if kind == "POINTER":
            assert "mode = pointer" in body and "kind = ptr64" in body
            pointers[key] = int(re.search(r"referent = (0x\w+)", body)[1], 16)
        elif kind == "ARRAY":
            size, idx, element = re.search(r"size: (\d+), index type: (0x\w+) .*element type: (0x\w+)", body).groups()
            arrays[key] = int(size), int(idx, 16), int(element, 16)
        elif kind == "PROCEDURE":
            assert "calling conv = cdecl" in body
            ret, count, args = re.search(r"return type = (0x\w+).*# args = (\d+), param list = (0x\w+)", body).groups()
            signatures[key] = int(ret, 16), int(count), int(args, 16)
        elif kind == "ARGLIST":
            lists[key] = [0 if x == "<no type>" else int(x, 16)
                          for x in re.findall(r"(?m)^\s*(0x\w+|<no type>)", body)]
    proc = re.search(r"S_GPROC32 .*`select_callback`\n.*\n\s*type = `(0x\w+)", text)[1]
    locations = {}
    for name, index, reg in re.findall(r"S_LOCAL .*`(\w+)`\n\s*type\s*=\s*(0x\w+).*flags = param\n.*S_DEFRANGE_REGISTER .*\n.*register = (\w+)", text):
        locations[name] = int(index, 16), reg
    reg, index = re.search(r"S_REGISTER .*`selected`\n.*register = (\w+), type = (0x\w+)", text).groups()
    locations["selected"] = int(index, 16), reg
    index, reg, offset = re.search(r"S_REGREL32 .*`samples`\n.*type = (0x\w+).*register = (\w+), offset = (-?\d+)", text).groups()
    locations["samples"] = int(index, 16), reg, int(offset)
    check(int(proc, 16), locations, pointers, signatures, lists, arrays)


for name, verify in [("coff", coff), ("pdb", pdb)]:
    dump = (work / name).read_text()
    try:
        verify(dump)
    except Exception:
        print(dump, file=sys.stderr)
        raise
PYTHON
echo "Win64 callback and data pointer types, array locals, parameter registers and PDB linking passed"
