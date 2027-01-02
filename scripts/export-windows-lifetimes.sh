#!/usr/bin/env bash
# Compile the program of check-jit-lifetimes.sh for Windows. The Windows job
# and check-wine.sh link it with tests/jit_faults.c and run it there.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/windows-lifetimes.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
# The final link supplies the runtime. Coil only asks for its name here.
ar rcs "$work/libarmature_jit.a"
"${COIL:-coil}" package --target x86_64-pc-windows-gnu --emit obj --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --link-static "armature_jit=$work/libarmature_jit.a" \
    testing/jit_lifetimes.coil -o "$work/lifetimes.obj"
mv "$work/lifetimes.obj" target/windows-lifetimes.obj
