#!/usr/bin/env bash
# Run after build-library.sh on Linux.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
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
for group in vararg_unwind guard_cleanup threads; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface "tests/typed_$group.c" \
        -Ltarget -larmature -Wl,-rpath,'$ORIGIN' -o "target/wasm-$group"
done
# Compile the other existing typed producer groups and validate every
# resulting module. The cases below also instantiate and run the code.
groups=(plain managed_stack managed_pairs widths checked cleanup cleanup-plain acquire fallible-plain
        handles handles-raw division slots moves memory compact args ffi
        division-plain wide wideabi slots-plain switch moves-plain memory-plain
        compact-plain args-plain pairs ffi-plain select scalars)
for flags in 0 1; do
    for group in "${groups[@]}"; do
        target/typed-wasm-host wasm32 "$flags" "$group" |
            node -e 'new WebAssembly.Module(require("node:fs").readFileSync(0))' ||
            { echo "Invalid wasm32 output for $group with flags $flags" >&2; exit 1; }
    done
    target/wasm-threads "$flags" | node tests/typed_unadapted.mjs
    target/typed-wasm "$flags" | node tests/typed_wasm.mjs
    target/typed-wasm "$flags" wide | node tests/typed_unwind_wasm.mjs wide
    target/typed-wasm-host wasm32 "$flags" vectors | node tests/typed_vectors_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" debug | node tests/typed_debug_wasm.mjs
    target/typed-wasm-host wasm32 "$flags" fallible | node tests/typed_handles_wasm.mjs
    target/typed-wasm-varargs wasm32 "$flags" | node tests/typed_varargs_wasm.mjs
    target/typed-wasm-tables wasm32 "$flags" | node tests/typed_tables_wasm.mjs
    for arch in wasm32-wasip1 wasm32-unknown-unknown; do
        target/typed-wasi "$arch" "$flags" | node tests/typed_wasi.mjs "$arch"
    done
done
# These modules require standard Wasm exception handling (try_table).
for flags in 2 3; do
    for group in conditional throwing pair_cleanup; do
        target/typed-wasm-host wasm32 "$flags" "$group" | node tests/typed_unwind_wasm.mjs "$group"
    done
    target/typed-wasm-host wasm32 "$flags" managed_pairs |
        node -e 'new WebAssembly.Module(require("node:fs").readFileSync(0))'
    target/wasm-vararg_unwind wasm32 "$flags" | node tests/typed_unwind_wasm.mjs vararg_unwind
    target/wasm-guard_cleanup wasm32 "$flags" debug | node tests/typed_unwind_wasm.mjs guard_cleanup
done
# What frames hold while an exception, a limit or a tail call ends them.
"${COIL:-coil}" --allow-write --allow-env --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/wasm_frames.coil -- target/wasm_frames.wasm
node tests/wasm_frames.mjs target/wasm_frames.wasm
