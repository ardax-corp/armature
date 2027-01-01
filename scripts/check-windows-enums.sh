#!/usr/bin/env bash
# Follow enum types and values independently in the input COFF and linked PDB.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-enums.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off examples/windows_enums.coil -o "$work/emit"
"$work/emit" > "$work/enums.obj"
"${LLVM_READOBJ:-llvm-readobj}" --codeview "$work/enums.obj" > "$work/coff"
"${LLD_LINK:-lld-link}" /dll /noentry /export:keep_direction /debug:full /nodefaultlib \
    /out:"$work/enums.dll" /pdb:"$work/enums.pdb" "$work/enums.obj"
"${LLVM_PDBUTIL:-llvm-pdbutil}" dump --types --symbols "$work/enums.pdb" > "$work/pdb"

python3 - "$work" <<'PYTHON'
from pathlib import Path
import re
import sys

work = Path(sys.argv[1])
expected = [("Reverse", "-7"), ("Neutral", "0"), ("Forward", "1"), ("Ahead", "1")]

# The linker can renumber types. Follow the field list, signature and
# each symbol's type independently in the two dumps.
obj = (work / "coff").read_text()
enum = re.search(r"Enum \((0x\w+)\) \{([^}]*Name: Direction\b[^}]*)\}", obj)
assert enum and "NumEnumerators: 4" in enum[2] and "UnderlyingType:" in enum[2], obj
assert re.search(r"UnderlyingType: .*\(0x72\)", enum[2]), obj
kind = enum[1]
fields = re.search(r"FieldListType: .*\((0x\w+)\)", enum[2])[1]
members = re.search(r"FieldList \(" + fields + r"\) \{(.*?)\n  \}", obj, re.S)
assert members and re.findall(r"EnumValue: (-?\d+)\s+Name: (\w+)", members[1]) == [
    (value, name) for name, value in expected
], obj
proc = re.search(r"Kind: S_GPROC32[^}]*FunctionType: .*\((0x\w+)\)[^}]*DisplayName: keep_direction", obj)
assert proc, obj
sig = re.search(r"Procedure \(" + proc[1] + r"\) \{([^}]*)\}", obj)
assert sig and "ReturnType: Direction (" + kind + ")" in sig[1], obj
args = re.search(r"ArgListType: .*\((0x\w+)\)", sig[1])[1]
assert re.search(r"ArgList \(" + args + r"\) \{[^}]*NumArgs: 1\s+Arguments \[\s+ArgType: Direction \(" + kind + r"\)", obj), obj
typed = r"[^}]*Type: Direction \(" + kind + r"\)"
assert re.search(r"Kind: S_LOCAL" + typed + r"[^}]*IsParameter[^}]*VarName: input\s*\}\s*\w+ \{\s*Kind: S_DEFRANGE_REGISTER\b[^}]*Register: CX\b", obj), obj
assert re.search(r"Kind: S_REGISTER" + typed + r"[^}]*\bAX\b[^}]*Name: result", obj), obj
assert re.search(r"Kind: S_CONSTANT" + typed + r"[^}]*Value: -7\s+\w*Name: reverse", obj), obj

pdb = (work / "pdb").read_text()
enum = re.search(r"(0x\w+) \| LF_ENUM .*`Direction`\n(?:.*\n)?\s*field list: (0x\w+), underlying type: 0x0*72\b", pdb)
assert enum, pdb
kind, fields = enum.groups()
members = re.search(fields + r" \| LF_FIELDLIST .*\n((?:\s*- LF_ENUMERATE .*\n)+)", pdb)
assert members and re.findall(r"LF_ENUMERATE \[(\w+) = (-?\d+)\]", members[1]) == expected, pdb
proc = re.search(r"S_GPROC32 .*`keep_direction`\n.*\n\s*type = `(0x\w+)", pdb)
assert proc, pdb
sig = re.search(proc[1] + r" \| LF_PROCEDURE .*\n\s*return type = " + kind + r", # args = 1, param list = (0x\w+)", pdb)
assert sig and re.search(sig[1] + r" \| LF_ARGLIST .*\n\s*" + kind + r": `Direction`", pdb), pdb
typed = r"type\s*=\s*" + kind + r" \(Direction\)"
assert re.search(r"S_LOCAL .*`input`\n\s*" + typed + r", flags = param\n.*S_DEFRANGE_REGISTER .*\n\s*register = CX\b", pdb), pdb
assert re.search(r"S_REGISTER .*`result`\n\s*register = AX, " + typed, pdb), pdb
assert re.search(r"S_CONSTANT .*`reverse`\n\s*" + typed + r", value = -7\b", pdb), pdb
PYTHON
echo "Win64 enum values, aliases, signature, narrow registers and constant survived PDB linking"
