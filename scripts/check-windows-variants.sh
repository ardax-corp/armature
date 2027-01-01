#!/usr/bin/env bash
# Follow tagged values and their overlapping payloads independently in the input COFF and linked PDB.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-variants.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_variants.coil -o "$work/emit"
"$work/emit" > "$work/variants.obj"
"${LLVM_READOBJ:-llvm-readobj}" --codeview "$work/variants.obj" > "$work/coff"
"${LLD_LINK:-lld-link}" /dll /noentry /export:read_operation /debug:full /nodefaultlib \
    /out:"$work/variants.dll" /pdb:"$work/variants.pdb" "$work/variants.obj"
"${LLVM_PDBUTIL:-llvm-pdbutil}" dump --types --symbols "$work/variants.pdb" > "$work/pdb"

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])


# The linker can renumber or merge types. Follow each local's own type index.
def verify(choice, operation, records, fields):
    kind, width, members = records[choice]
    assert kind == "UNION" and width == 16
    views = fields[members]
    assert [(name, offset) for name, _, offset in views] == [
        ("header", 0), ("case_0x00000001", 0), ("case_0x00000002", 0)]
    expected = [("tag", operation, 8), ("debit", 0x76, 0), ("credit", 0x77, 0)]
    for (_, index, _), member in zip(views, expected):
        kind, size, members = records[index]
        assert kind == "STRUCTURE" and size == width
        assert fields[members] == [member]


def coff(text):
    records, fields = {}, {}
    for kind, index, body in re.findall(r"^  (Struct|Union|FieldList|Enum) \((0x\w+)\) \{(.*?)^  \}", text, re.M | re.S):
        key = int(index, 16)
        if kind == "FieldList":
            fields[key] = [(name, int(t, 16), int(offset, 0)) for t, offset, name in re.findall(
                r"Type: .*?(0x\w+)\)?\s+FieldOffset: (\w+)\s+Name: (\w+)", body)]
        elif kind == "Enum":
            assert "Name: Operation" in body and re.search(r"UnderlyingType: .*\(0x75\)", body)
            operation = key
        elif "ForwardReference" not in body:
            size = int(re.search(r"SizeOf: (\d+)", body)[1])
            members = int(re.search(r"FieldList: .*\((0x\w+)\)", body)[1], 16)
            assert int(re.search(r"MemberCount: (\d+)", body)[1]) == len(fields[members])
            records[key] = ("STRUCTURE" if kind == "Struct" else "UNION"), size, members
    assert re.findall(r"EnumValue: (\d+)\s+Name: (\w+)", text) == [("1", "Debit"), ("2", "Credit")]
    current = re.search(r"Kind: S_REGREL32[^}]*VarName: choice", text)[0]
    assert "Register: RCX" in current and int(re.search(r"Offset: (\w+)", current)[1], 0) == 0
    choice = int(re.search(r"Type: Choice \((0x\w+)\)", current)[1], 16)
    result = re.search(r"Kind: S_REGISTER[^}]*Name: operation", text)[0]
    assert "EAX" in result and int(re.search(r"Type: Operation \((0x\w+)\)", result)[1], 16) == operation
    verify(choice, operation, records, fields)


def pdb(text):
    records, fields = {}, {}
    for index, kind, body in re.findall(r"(?m)^\s*(0x\w+) \| LF_(\w+) (.*\n(?:[ \t]{6,}.*\n)*)", text):
        key = int(index, 16)
        if kind == "FIELDLIST":
            fields[key] = [(name, int(t, 16), int(offset)) for name, t, offset in re.findall(
                r"LF_MEMBER \[name = `(\w+)`, Type = (0x\w+).*?, offset = (\d+)", body)]
        elif kind == "ENUM":
            assert "`Operation`" in body and re.search(r"underlying type: 0x0*75\b", body)
            operation = key
        elif kind in ("STRUCTURE", "UNION") and "forward ref" not in body:
            size = int(re.search(r"sizeof (\d+)", body)[1])
            members = int(re.search(r"field list: (0x\w+)", body)[1], 16)
            records[key] = kind, size, members
    assert re.findall(r"LF_ENUMERATE \[(\w+) = (\d+)\]", text) == [("Debit", "1"), ("Credit", "2")]
    current = re.search(r"S_REGREL32 .*`choice`\n.*type = (0x\w+) \(Choice\).*register = RCX, offset = 0\b", text)
    result = re.search(r"S_REGISTER .*`operation`\n.*register = EAX, type = (0x\w+) \(Operation\)", text)
    assert current and result and int(result[1], 16) == operation
    verify(int(current[1], 16), operation, records, fields)


for name, check in [("coff", coff), ("pdb", pdb)]:
    dump = (work / name).read_text()
    try:
        check(dump)
    except Exception:
        print(dump, file=sys.stderr)
        raise
PYTHON
echo "Win64 tagged union, trailing enum, payload views and variable locations survived PDB linking"
