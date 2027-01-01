#!/usr/bin/env bash
# Run after build-coil-wasm.sh with the Emscripten SDK on PATH.
set -euo pipefail
cd "$(dirname "$0")/.."
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget/coil-wasm -Iinterface tests/typed_web.c \
    -Ltarget/coil-wasm -larmature -Wl,-rpath,'$ORIGIN/coil-wasm' -o target/typed-web
target/typed-web >target/typed-web.wasm.o
"${EMCC:-emcc}" --no-entry -sMODULARIZE=1 -sWASM_ASYNC_COMPILATION=0 \
    -sWASM_BIGINT=1 -sALLOW_MEMORY_GROWTH=1 -sEXPORTED_RUNTIME_METHODS=HEAPU8 \
    -sEXPORTED_FUNCTIONS=_run,_pages,_grow,_sp,_fill,_malloc,_free \
    tests/typed_web.c target/typed-web.wasm.o -o target/typed-web.cjs
node tests/typed_web.mjs
