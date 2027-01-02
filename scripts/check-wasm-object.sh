#!/usr/bin/env bash
# Run after build-library.sh on Linux. Resolve a typed C producer's
# definition against calls and data emitted by the general object writer.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_wasm.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o target/typed-wasm-object
target/typed-wasm-object 1 object >target/increment.wasm.o
"${COIL:-coil}" --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/wasm.coil -- wasm32-object >target/fixture.wasm.o
"${WASM_LD:-wasm-ld}" --no-entry --export-all --export-table --growable-table \
    target/increment.wasm.o target/fixture.wasm.o -o target/linked.wasm
node tests/wasm.mjs --linked <target/linked.wasm
for object in first second; do
    "${COIL:-coil}" --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        testing/wasm_link.coil -- "$object" >"target/$object.wasm.o"
done
"${WASM_LD:-wasm-ld}" --no-entry target/first.wasm.o target/second.wasm.o -o target/linked-names.wasm
node tests/wasm_link.mjs target/linked-names.wasm
# Each instance of a linked module has the stack it is given too.
"${COIL:-coil}" --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/wasm_threads.coil -- object >target/threads.wasm.o
"${WASM_LD:-wasm-ld}" --no-entry --stack-first --import-memory --shared-memory --max-memory=4194304 \
    target/threads.wasm.o -o target/linked-threads.wasm
node tests/wasm_threads.mjs --linked <target/linked-threads.wasm
