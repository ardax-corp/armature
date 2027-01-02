#!/usr/bin/env bash
# The backend and the typed C interface must not depend on any adapter.
# Run their interface tests without adapters/ on the module path.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
if grep -rnE '\bcoil::|adapters/|coil_wasm::|coil_(wasm|wasi)_' src interface || grep -nE '\bcoil::' tests/*.coil benchmarks/*.coil; then
    echo "src/, interface/ and their tests must not use an adapter" >&2
    exit 1
fi
mkdir -p target
work=$(mktemp -d target/interface-tests.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
tests=$(grep -lE '^use typed::' tests/*.coil)
cp $tests "$work"
"${COIL:-coil}" test --root testing --root interface --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" "$work"
