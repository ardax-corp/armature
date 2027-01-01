#!/usr/bin/env bash
# Link both tested objects into one relocatable fixture for Windows DbgHelp.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-debug.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
scripts/check-windows-locals.sh --export-object "$work/locals.obj"
scripts/check-windows-inline.sh --export-object "$work/inline.obj"
# Keep the PDB reference portable between the Linux and Windows runners.
"${LLD_LINK:-lld-link}" /dll /noentry /debug:full /pdbaltpath:armature-debug.pdb \
    /export:sum_fifth /export:double_input /implib:"$work/debug.lib" \
    /out:target/armature-debug.dll /pdb:target/armature-debug.pdb \
    "$work/locals.obj" "$work/inline.obj"
"${LLVM_READOBJ:-llvm-readobj}" --coff-exports --coff-debug-directory \
    target/armature-debug.dll > "$work/image"
grep -F 'PDBFileName: armature-debug.pdb' "$work/image"
for name in double_input sum_fifth; do
    grep -F "Name: $name" "$work/image"
done
test -s target/armature-debug.pdb

# PDB merging renumbers type indices and moves the second object's PCs.
# Resolve the final export addresses, independent of the linker's ordering.
python3 - "$work/image" <<'PYTHON'
from pathlib import Path
import re
import shutil
import subprocess
import sys

exports = dict(re.findall(r"Name: (\w+)\s+RVA: (0x\w+)", Path(sys.argv[1]).read_text()))
symbolizer = shutil.which("llvm-symbolizer")
if symbolizer:
    for name, offset, expected in [
        ("sum_fifth", 18, [("sum_fifth", "windows_locals", 3)]),
        ("double_input", 7, [("accumulate", "windows_inline", 8),
                             ("combine", "windows_inline", 6),
                             ("double_input", "windows_inline", 3)]),
    ]:
        pc = int(exports[name], 16) + offset
        trace = subprocess.check_output([symbolizer, "--obj=target/armature-debug.dll",
                                         "--relative-address", "--inlines", hex(pc)], text=True)
        frames = [(func, file, int(line)) for func, file, line in
                  re.findall(r"(\w+)\n.*(windows_\w+)\.coil:(\d+):", trace)]
        assert frames == expected, trace
    print("Resolved both relocated exports in the merged PDB")
PYTHON
