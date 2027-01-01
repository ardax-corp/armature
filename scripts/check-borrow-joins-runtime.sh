#!/usr/bin/env bash
# Run borrowed joins against real Coil objects through the x86-64 Linux bridge.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/borrow-joins-runtime.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
coil=${COIL:-coil}
args=(--root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off adapters/fixtures/direct_owned.coil)
names=(choose_row mixed_row measure pick_double pick_flag)
macros=(OWN_CHOOSE OWN_MIXED OWN_MEASURE OWN_DOUBLE OWN_FLAG)
roots=$(IFS=,; echo "${names[*]}")

"$coil" compile "${args[@]}" -o "$work/input.ccoil"
"$host" "$work/input.ccoil" "$roots" x86_64 --typed --optimize --borrow-joins \
    --array-len test_length --array-borrow test_borrow --array-read test_read >"$work/joins.o"
# The shared bridge defines RC hooks. Ensure the generated object cannot use them.
nm -u "$work/joins.o" | awk '{print $NF}' | LC_ALL=C sort >"$work/imports"
printf '%s\n' test_borrow test_length test_read | diff -u - "$work/imports"

"$coil" package --release --emit obj "${args[@]}" -o "$work/program.o"
python3 testing/runtime_symbols.py "$work/program.o" "${names[@]}" >"$work/ids"
mapfile -t ids <"$work/ids"
expose=(--globalize-symbol=coil_native_rc --globalize-symbol=coil_native_len --globalize-symbol=coil_native_index)
weaken=()
defines=(-DOWNED -DELEMENTS)
for i in "${!names[@]}"; do
    expose+=("--globalize-symbol=${ids[i]}")
    weaken+=("--weaken-symbol=${ids[i]}")
    defines+=("-D${macros[i]}=${ids[i]}")
done
objcopy "${expose[@]}" "$work/program.o" "$work/exposed.o"
objcopy "${weaken[@]}" "$work/exposed.o" "$work/runtime.o"
cc "${defines[@]}" tests/direct_handles_bridge.S tests/direct_handles_runtime.c \
    "$work/runtime.o" "$work/joins.o" -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -o "$work/mixed"
"$work/mixed" >"$work/output" 2>"$work/counts"
grep -Fxq 'borrows 7 reads 4 retains 0 releases 0 lengths 15' "$work/counts" || { cat "$work/counts" >&2; exit 1; }
for engine in native wasm; do
    "$coil" --engine "$engine" "${args[@]}" >"$work/$engine"
    diff -u "$work/$engine" "$work/output"
done
echo 'Borrowed joins matched native and Wasm with zero retain/release calls'
