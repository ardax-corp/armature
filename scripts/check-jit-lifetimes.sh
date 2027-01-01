#!/usr/bin/env bash
# Inject failures into the Linux JIT runtime while another image is live.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/jit-lifetimes.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -fPIC -pthread -Iruntime -c tests/jit_faults.c -o "$work/faults.o"
ar rcs "$work/libarmature_jit.a" "$work/faults.o"
"${COIL:-coil}" package --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --allow-memory \
    --allow-dload armature_jit --link-static "armature_jit=$work/libarmature_jit.a" \
    testing/jit_lifetimes.coil -o "$work/lifetimes"
"$work/lifetimes"
