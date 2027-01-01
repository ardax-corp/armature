#!/usr/bin/env bash
# Run after build-library.sh on Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_wasm.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o target/typed-wasm
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_host.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o target/typed-wasm-host
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_varargs.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o target/typed-wasm-varargs
for flags in 0 1; do
    target/typed-wasm "$flags" | node tests/typed_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" vectors | node tests/typed_vectors_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" debug | node tests/typed_debug_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" fallible | node tests/typed_handles_wasm.mjs
    target/typed-wasm-varargs wasm32 "$flags" | node tests/typed_varargs_wasm.mjs
done
