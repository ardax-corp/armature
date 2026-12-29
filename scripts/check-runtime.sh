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
names=(retained::choose_text retained::sign_text 'retained::sign_text$own'
       samples::numbers samples::doubles samples::flags samples::octets samples::size samples::fits
       samples::read_int samples::read_float samples::read_bool samples::read_byte)
macros=(CHOOSE SIGN OWN NUMBERS DOUBLES FLAGS OCTETS SIZE FITS READ_INT READ_FLOAT READ_BOOL READ_BYTE)
scripts/archive-object.sh "$work/program.ccoil" "$(IFS=,; echo "${names[*]}")" \
    x86_64 "$work/armature.o" --coil-rc

# Resolve only the selected private definitions in a disposable object.
# Their indices vary with the compiler and dependencies.
python3 testing/runtime_symbols.py "$work/program.o" "${names[@]}" > "$work/ids"
mapfile -t ids < "$work/ids"
expose=(--globalize-symbol=coil_native_rc --globalize-symbol=coil_native_alloc --globalize-symbol=coil_native_len --globalize-symbol=coil_native_index)
weaken=()
defines=()
for i in "${!names[@]}"; do
    expose+=("--globalize-symbol=${ids[i]}")
    weaken+=("--weaken-symbol=${ids[i]}")
    defines+=("-D${macros[i]}=${ids[i]}")
done
objcopy "${expose[@]}" "$work/program.o" "$work/exposed.o"
objcopy "${weaken[@]}" "$work/exposed.o" "$work/runtime.o"
cc "${defines[@]}" tests/runtime_bridge.S tests/runtime_count.c \
    "$work/runtime.o" "$work/armature.o" -Wl,--wrap=coil_native_rc,--wrap=coil_native_alloc,--wrap=coil_native_len,--wrap=coil_native_index,--gc-sections \
    -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o "$work/mixed"
"$work/mixed" > "$work/actual" 2> "$work/log" || { cat "$work/log" >&2; exit 1; }
grep -Fxq 'Armature allocations 68 lengths 102 reads 68 retains 102 releases 34' "$work/log" || { cat "$work/log" >&2; exit 1; }
for engine in native wasm; do
    coil --engine "$engine" "${args[@]}" > "$work/$engine"
    diff -u "$work/$engine" "$work/actual"
done
echo "Coil runtime and Armature matched native and Wasm with 68 allocations, 102 length checks, 68 indexed reads, 102 retains and 34 releases"
