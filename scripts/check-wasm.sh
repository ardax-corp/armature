#!/usr/bin/env bash
# Execute the target output with an independent WebAssembly implementation.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
"${COIL:-coil}" --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/wasm.coil | node tests/wasm.mjs
"${COIL:-coil}" --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/wasm_threads.coil | node tests/wasm_threads.mjs
