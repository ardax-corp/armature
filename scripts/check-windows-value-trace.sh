#!/usr/bin/env bash
# Link the function of check-value-trace.sh into a DLL with a PDB for
# tests/windows_value_trace.c, which follows its variable on Windows.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/windows-trace.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --root testing --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    --fold-calls off testing/emit_value_trace.coil -o "$work/emit"
"$work/emit" x86_64-windows >"$work/follow.obj"
# The function calls back into the program that loads it.
printf 'LIBRARY windows-trace.exe\nEXPORTS\n  probe\n' >"$work/host.def"
link=${LLD_LINK:-lld-link}
"$link" /lib /machine:x64 /def:"$work/host.def" /out:"$work/host.lib"
"$link" /dll /noentry /debug:full /pdbaltpath:armature-trace.pdb /export:follow \
    /implib:"$work/follow.lib" /out:target/armature-trace.dll /pdb:target/armature-trace.pdb \
    "$work/follow.obj" "$work/host.lib"
test -s target/armature-trace.pdb
