#!/usr/bin/env bash
# Test-only mixed link. Build the optional archive driver first.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
if [[ $(uname -sm) != "Linux x86_64" ]]; then
    echo "The mixed runtime fixture requires x86-64 Linux" >&2
    exit 1
fi
work=$(mktemp -d target/runtime-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
args=(--root adapters/fixtures --root "${COIL_STDLIB:-../coil-stdlib/src}"
      --fold-calls off --auto-par off testing/rc_program.coil)
coil compile "${args[@]}" -o "$work/program.ccoil"
coil package --release --emit obj "${args[@]}" -o "$work/program.o"
scripts/archive-object.sh "$work/program.ccoil" 'retained::choose_text,retained::sign_text,retained::sign_text$own' \
    x86_64 "$work/armature.o" --coil-rc

# Resolve only these three private definitions in a disposable object. Their
# indices vary with the compiler and dependencies. Never guess their order.
python3 testing/runtime_symbols.py "$work/program.o" > "$work/ids"
mapfile -t ids < "$work/ids"
objcopy --globalize-symbol=coil_native_rc --globalize-symbol="${ids[0]}" \
    --globalize-symbol="${ids[1]}" --globalize-symbol="${ids[2]}" "$work/program.o" "$work/exposed.o"
objcopy --weaken-symbol="${ids[0]}" --weaken-symbol="${ids[1]}" --weaken-symbol="${ids[2]}" \
    "$work/exposed.o" "$work/runtime.o"
cc -DCHOOSE="${ids[0]}" -DSIGN="${ids[1]}" -DOWN="${ids[2]}" tests/runtime_bridge.S tests/runtime_count.c \
    "$work/runtime.o" "$work/armature.o" -Wl,--wrap=coil_native_rc,--gc-sections \
    -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o "$work/mixed"
"$work/mixed" > "$work/actual" 2> "$work/log" || { cat "$work/log" >&2; exit 1; }
grep -Fxq 'Armature retains 34 releases 34' "$work/log" || { cat "$work/log" >&2; exit 1; }
for engine in native wasm; do
    coil --engine "$engine" "${args[@]}" > "$work/$engine"
    diff -u "$work/$engine" "$work/actual"
done
echo "Coil runtime and Armature matched native and Wasm with 34 retains and 34 releases"
