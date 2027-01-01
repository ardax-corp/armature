#!/usr/bin/env bash
# Follow recursive records and union fields independently in the input COFF and linked PDB.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-records.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_records.coil -o "$work/emit"
"$work/emit" > "$work/records.obj"
"${LLVM_READOBJ:-llvm-readobj}" --codeview "$work/records.obj" > "$work/coff"
"${LLD_LINK:-lld-link}" /dll /noentry /export:next_node /debug:full /nodefaultlib \
    /out:"$work/records.dll" /pdb:"$work/records.pdb" "$work/records.obj"
"${LLVM_PDBUTIL:-llvm-pdbutil}" dump --types --symbols "$work/records.pdb" > "$work/pdb"

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])


# The linker can renumber every type. Check the graph in each dump separately.
def verify(forwards, definitions, fields, pointers, locals):
    node = forwards["Node"]
    sample = forwards["Sample"]
    current, size, members = definitions["Node"]
    payload, width, views = definitions["Sample"]
    assert size == 16 and width == 4
    pointer = fields[members][0][1]
    assert pointers[pointer] == node
    assert fields[members] == [("next", pointer, 0), ("sample", sample, 8), ("count", 0x75, 12)]
    assert fields[views] == [("value", 0x40, 0), ("bits", 0x75, 0)]
    assert locals == {"current": (current, "RCX", 0), "payload": (payload, "RCX", 8)}


def coff(text):
    forwards, definitions, fields, pointers, locals = {}, {}, {}, {}, {}
    for kind, index, body in re.findall(r"^  (Struct|Union|FieldList|Pointer) \((0x\w+)\) \{(.*?)^  \}", text, re.M | re.S):
        key = int(index, 16)
        if kind == "Pointer":
            assert "PtrType: Near64" in body
            pointers[key] = int(re.search(r"PointeeType: Node \((0x\w+)\)", body)[1], 16)
        elif kind == "FieldList":
            fields[key] = [(name, int(t, 16), int(offset, 0)) for t, offset, name in re.findall(
                r"Type: .*\((0x\w+)\)\s+FieldOffset: (\w+)\s+Name: (\w+)", body)]
        else:
            name = re.search(r"Name: (\w+)", body)[1]
            assert kind == {"Node": "Struct", "Sample": "Union"}[name]
            if "ForwardReference" in body:
                forwards[name] = key
            else:
                size = int(re.search(r"SizeOf: (\d+)", body)[1])
                members = int(re.search(r"FieldList: .*\((0x\w+)\)", body)[1], 16)
                assert int(re.search(r"MemberCount: (\d+)", body)[1]) == len(fields[members])
                definitions[name] = key, size, members
    for body in re.findall(r"Kind: S_REGREL32[^}]+", text):
        name = re.search(r"VarName: (\w+)", body)[1]
        t = int(re.search(r"Type: .*\((0x\w+)\)", body)[1], 16)
        locals[name] = t, re.search(r"Register: (\w+)", body)[1], int(re.search(r"Offset: (\w+)", body)[1], 0)
    verify(forwards, definitions, fields, pointers, locals)


def pdb(text):
    forwards, definitions, fields, pointers, locals = {}, {}, {}, {}, {}
    targets = {}
    for index, kind, body in re.findall(r"(?m)^\s*(0x\w+) \| LF_(\w+) (.*\n(?:[ \t]{6,}.*\n)*)", text):
        key = int(index, 16)
        if kind == "POINTER":
            assert "kind = ptr64" in body
            pointers[key] = int(re.search(r"referent = (0x\w+)", body)[1], 16)
        elif kind == "FIELDLIST":
            fields[key] = [(name, int(t, 16), int(offset)) for name, t, offset in re.findall(
                r"LF_MEMBER \[name = `(\w+)`, Type = (0x\w+).*?, offset = (\d+)", body)]
        elif kind in ("STRUCTURE", "UNION"):
            name = re.search(r"`(\w+)`", body)[1]
            assert kind == {"Node": "STRUCTURE", "Sample": "UNION"}[name]
            if "forward ref" in body:
                forwards[name] = key
                targets[name] = int(re.search(r"forward ref \(-> (0x\w+)\)", body)[1], 16)
            else:
                size = int(re.search(r"sizeof (\d+)", body)[1])
                members = int(re.search(r"field list: (0x\w+)", body)[1], 16)
                definitions[name] = key, size, members
    assert targets == {name: data[0] for name, data in definitions.items()}
    for name, t, reg, offset in re.findall(
            r"S_REGREL32 .*`(\w+)`\n.*type = (0x\w+).*register = (\w+), offset = (-?\d+)", text):
        locals[name] = int(t, 16), reg, int(offset)
    verify(forwards, definitions, fields, pointers, locals)


for name, check in [("coff", coff), ("pdb", pdb)]:
    dump = (work / name).read_text()
    try:
        check(dump)
    except Exception:
        print(dump, file=sys.stderr)
        raise
PYTHON
echo "Win64 recursive pointers, record and union fields and memory locations survived PDB linking"
