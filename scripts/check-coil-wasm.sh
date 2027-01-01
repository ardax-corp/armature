#!/usr/bin/env bash
# Run after build-coil-wasm.sh. Use the same typed producers as the core tests.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
"${COIL:-coil}" test --root src --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    adapters/coil_wasm/tests/runtime.coil
for group in wasi threads; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget/coil-wasm -Iinterface "tests/typed_$group.c" \
        -Ltarget/coil-wasm -larmature -Wl,-rpath,'$ORIGIN' -o "target/coil-wasm/$group"
done
for flags in 0 1; do
    for abi in physical prelude; do
        target/coil-wasm/wasi wasm32-wasip1 "$flags" "$abi" | node tests/typed_wasi.mjs wasm32-wasip1 "$abi"
    done
    target/coil-wasm/wasi wasm32-wasip1 "$flags" cached | node tests/typed_wasi.mjs wasm32-wasip1 prelude
    target/coil-wasm/threads "$flags" | node tests/typed_threads.mjs
done
