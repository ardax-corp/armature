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
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_tables.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o target/typed-wasm-tables
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_wasi.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o target/typed-wasi
# Compile the other existing typed producer groups and validate every
# resulting module. The cases below also instantiate and run the code.
groups=(plain managed_stack managed_pairs widths checked acquire fallible-plain
        handles handles-raw division slots moves memory compact args ffi
        division-plain wide wideabi slots-plain switch moves-plain memory-plain
        compact-plain args-plain pairs ffi-plain select scalars)
for flags in 0 1; do
    for group in "${groups[@]}"; do
        target/typed-wasm-host wasm32 "$flags" "$group" |
            node -e 'new WebAssembly.Module(require("node:fs").readFileSync(0))' ||
            { echo "Invalid wasm32 output for $group with flags $flags" >&2; exit 1; }
    done
    target/typed-wasm "$flags" | node tests/typed_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" vectors | node tests/typed_vectors_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" debug | node tests/typed_debug_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" fallible | node tests/typed_handles_wasm.mjs
    target/typed-wasm-varargs wasm32 "$flags" | node tests/typed_varargs_wasm.mjs
    target/typed-wasm-tables wasm32 "$flags" | node tests/typed_tables_wasm.mjs
    for arch in wasm32-wasip1 wasm32-unknown-unknown; do
        target/typed-wasi "$arch" "$flags" | node tests/typed_wasi.mjs "$arch"
    done
done
