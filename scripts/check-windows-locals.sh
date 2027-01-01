#!/usr/bin/env bash
# Cross-compile and inspect AMD64 CodeView signatures and locals before and after PDB linking.
set -euo pipefail
if [[ $# != 0 && ( $# != 2 || $1 != --export-object || -z ${2:-} ) ]]; then
    echo "usage: $0 [--export-object PATH]" >&2
    exit 2
fi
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
    "$pdbutil" dump --types --symbols -l "$work/leaf.pdb" > "$work/pdb"
fi

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
obj = (work / "coff").read_text()
# Follow the procedure's type references independently in each output.
# All five I64 parameters must survive even with one named parameter symbol.
proc = re.search(r"Kind: S_GPROC32[^}]*FunctionType: .*\((0x\w+)\)[^}]*DisplayName: sum_fifth", obj)
assert proc, obj
sig = re.search(r"Procedure \(" + proc[1] + r"\) \{([^}]*)\}", obj)
assert sig and "LF_PROCEDURE" in sig[1] and "NumParameters: 5" in sig[1], obj
assert re.search(r"ReturnType: .*\(0x76\)", sig[1]) and "CallingConvention: NearC" in sig[1], obj
args = re.search(r"ArgListType: .*\((0x\w+)\)", sig[1])
assert args, obj
params = re.search(r"ArgList \(" + args[1] + r"\) \{([^}]*)\}", obj)
assert params and "LF_ARGLIST" in params[1] and "NumArgs: 5" in params[1], obj
assert len(re.findall(r"ArgType: .*\(0x76\)", params[1])) == 5, obj

# Procedure, three lexical blocks, three scalar ranges, six word ranges and lines.
for kind in ("SECREL", "SECTION"):
    assert obj.count("IMAGE_REL_AMD64_" + kind + " sum_fifth") == 14, obj
expected = """S_GPROC32 S_LOCAL S_DEFRANGE_REGISTER S_BLOCK32 S_REGISTER
              S_REGISTER S_REGISTER S_CONSTANT S_CONSTANT S_REGREL32
              S_LOCAL S_DEFRANGE_REGISTER S_DEFRANGE_REGISTER_REL
              S_LOCAL S_DEFRANGE_SUBFIELD_REGISTER S_DEFRANGE_SUBFIELD_REGISTER
              S_BLOCK32 S_REGISTER
              S_CONSTANT S_LOCAL S_DEFRANGE_SUBFIELD_REGISTER S_DEFRANGE_REGISTER_REL
              S_END S_BLOCK32 S_REGISTER S_LOCAL S_DEFRANGE_REGISTER_REL
              S_DEFRANGE_SUBFIELD_REGISTER S_END S_END S_END""".split()
assert re.findall(r"Kind: (S_\w+)", obj) == expected, obj
blocks = re.findall(r"Kind: S_BLOCK32[^}]*?CodeSize: (0x\w+)\s+CodeOffset: sum_fifth\+(0x\w+)", obj)
assert [(int(offset, 16), int(size, 16)) for size, offset in blocks] == [(0, 23), (18, 4), (22, 1)], obj
assert re.findall(r"LineNumberStart: (\d+)", obj) == ["2", "3", "4"], obj
for name, location in (("first", "RCX"), ("fifth", "RSP"), ("subtotal", "RAX"),
                       ("adjustment", "Value: -7"), ("result", "RAX")):
    assert re.search(r"Kind: S_\w+[^}]*" + location + r"[^}]*Name: " + name + r"\b", obj), obj
narrow = [("low_byte", "69", "CL"), ("low_word", "72", "CX"),
          ("minimum", "68", "Value: -128"), ("maximum", "73", "Value: 65535")]
for name, code, value in narrow:
    assert re.search(r"Kind: S_\w+[^}]*Type: .*\(0x" + code + r"\)[^}]*\b" + value
                     + r"\b[^}]*Name: " + name + r"\b", obj), obj
assert "Offset: 0x28" in obj and "windows_locals.coil" in obj
assert re.search(r"Kind: S_LOCAL[^}]*IsParameter[^}]*VarName: second", obj), obj
assert obj.count("IsParameter") == 1 and "VarName: saved" in obj, obj
ranges = re.findall(r"OffsetStart: sum_fifth\+(0x\w+)[^}]*Range: (0x\w+)", obj)
assert [(int(at, 16), int(size, 16)) for at, size in ranges] == [
    (0, 23), (3, 5), (8, 10), (0, 23), (0, 23), (18, 4), (18, 4), (22, 1), (22, 1)
], obj
# Follow the vector local to its four-element signed array type.
lanes = re.search(r"Kind: S_LOCAL[^}]*Type: .*?(0x\w+)[^}]*VarName: lanes", obj)
assert lanes, obj
array = re.search(r"Array \(" + lanes[1] + r"\) \{([^}]*)\}", obj)
assert array and "LF_ARRAY" in array[1] and re.search(r"SizeOf: 16\b", array[1]), obj
assert re.search(r"ElementType: .*\(0x74\)", array[1]), obj
assert re.search(r"IndexType: .*\(0x23\)", array[1]), obj
# Flip the locations between the two views. A field at offset zero
# must still be marked as a piece, even when it resides in memory.
wide = [("subtotal_fifth", "78"), ("saved_result", "79")]
for name, code in wide:
    assert re.search(r"Kind: S_LOCAL[^}]*Type: .*\(0x" + code + r"\)[^}]*VarName: " + name, obj), obj
pieces = re.findall(r"Kind: S_DEFRANGE_SUBFIELD_REGISTER[^}]*Register: (\w+)[^}]*OffsetInParent: (\d+)", obj)
assert pieces == [("RCX", "0"), ("RDX", "8"), ("RAX", "0"), ("RAX", "8")], obj
spills = re.findall(r"BaseRegister: RSP[^}]*HasSpilledUDTMember: Yes\s+OffsetInParent: (\d+)\s+BasePointerOffset: (\d+)", obj)
assert spills == [("8", "40"), ("0", "8")], obj
assert "BaseRegister: RSP" in obj and "BasePointerOffset: 8" in obj, obj

if (work / "pdb").exists():
    pdb = (work / "pdb").read_text()
    assert "windows_locals.coil" in pdb and "sum_fifth" in pdb, pdb
    proc = re.search(r"S_GPROC32 .*`sum_fifth`\n.*\n\s*type = `(0x\w+)\b", pdb)
    assert proc, pdb
    sig = re.search(proc[1] + r" \| LF_PROCEDURE .*\n.*return type = 0x0*76 .*# args = 5, param list = (0x\w+)", pdb)
    assert sig, pdb
    assert re.search(sig[1] + r" \| LF_ARGLIST .*(?:\n\s*0x0*76 .*){5}", pdb), pdb
    assert "register = RCX" in pdb and "register = RSP, offset = 40" in pdb, pdb
    for name, code, value in narrow:
        details = re.search(r"S_\w+ .*`" + name + r"`\n(.*)", pdb)
        assert details and re.search(r"type = 0x0*" + code + r"\b", details[1]), pdb
        assert re.search(r"\b" + value.replace("Value: ", "value = ") + r"\b", details[1]), pdb
    assert pdb.count("register = RAX") == 5 and "value = -7" in pdb, pdb
    assert re.search(r"S_LOCAL .*`second`\n.*flags = param", pdb), pdb
    assert re.search(r"S_LOCAL .*`saved`\n.*flags = none", pdb), pdb
    # llvm-pdbutil reports decimal section offsets, including the entry's
    # 16 bytes of code and padding. Verify that the linker relocated each range.
    regs = re.findall(r"S_DEFRANGE_REGISTER .*\n.*register = (\w+), .*range start = 0001:(\d+), length = (\d+)", pdb)
    assert [(reg, int(at), int(size)) for reg, at, size in regs] == [("RDX", 16, 23), ("RAX", 19, 5)], pdb
    assert re.search(r"S_DEFRANGE_REGISTER_REL .*\n.*register = RSP, offset = 8,.*\n.*range = \[0001:0*24,\+10\)", pdb), pdb
    for name, code in wide:
        assert re.search(r"S_LOCAL .*`" + name + r"`\n\s*type\s*=\s*0x0*" + code + r"\b", pdb), pdb
    # The linker can assign a different array type index.
    lanes = re.search(r"S_LOCAL .*`lanes`\n\s*type\s*=\s*(0x\w+)", pdb)
    assert lanes, pdb
    array = re.search(lanes[1] + r" \| LF_ARRAY .*\n\s*(.*)", pdb)
    assert array and re.search(r"size: 16, index type: 0x0*23 .*element type: 0x0*74\b", array[1]), pdb
    # Both pieces need the relocated address of their enclosing block.
    pieces = re.findall(r"S_DEFRANGE_SUBFIELD_REGISTER .*\n.*register = (\w+), .*offset in parent = (\d+)\n.*range = \[0001:(\d+),\+(\d+)\)", pdb)
    assert [(reg, int(off), int(at), int(size)) for reg, off, at, size in pieces] == [
        ("RCX", 0, 16, 23), ("RDX", 8, 16, 23), ("RAX", 0, 34, 4), ("RAX", 8, 38, 1)
    ], pdb
    spills = re.findall(r"S_DEFRANGE_REGISTER_REL .*\n.*register = RSP, offset = (\d+), offset in parent = (\d+), has spilled udt = true\n.*range = \[0001:(\d+),\+(\d+)\)", pdb)
    assert [tuple(map(int, p)) for p in spills] == [(40, 8, 34, 4), (8, 0, 38, 1)], pdb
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
    print("Linked PDB function types, lexical scopes and variable locations passed")
PYTHON
if [[ $# == 2 ]]; then
    cp -- "$work/leaf.obj" "$2"
fi
echo "AMD64 CodeView local variables and PDB linking passed"
