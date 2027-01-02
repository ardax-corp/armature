#!/usr/bin/env bash
# Write ordinary signatures with vectors for the systems that Linux can't run
# directly. scripts/run-graph-fixtures.sh links and runs them.
# The Linux ABIs are in scripts/check-vector-abi.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
out=${ARMATURE_GRAPH_FIXTURES:-target/graph-fixtures}
mkdir -p target "$out"
work=$(mktemp -d target/vector-signatures.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/vector_signature.coil -o "$work/emit"
for target in x86_64-windows; do
    mkdir -p "$out/$target-vector-signatures"
    "$work/emit" "c-${target#*-}" plain 7 >"$out/$target-vector-signatures/vector_signature.h"
    for mode in frames plain; do
        "$work/emit" "$target" "$mode" 7 >"$out/$target-vector-signatures-$mode.o"
    done
    echo "$target vector signatures written"
done
