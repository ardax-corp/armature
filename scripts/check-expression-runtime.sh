#!/usr/bin/env bash
# Run Coil's original tree benchmark, replacing both the constructor
# and the evaluator together in each mixed executable.
set -euo pipefail
example=enum_payload_walk
constructor=build
reader=eval
bridge_flags=()
if [[ ${1:-} == --tree-words || ${1:-} == --build-words ]]; then
    example=binary_trees
    constructor=bottom_up
    reader='item_check$words'
    if [[ $1 == --build-words ]]; then
        constructor='bottom_up$words'
        bridge_flags+=(-DBUILD_WORDS)
    fi
    shift
fi
: "${1:?expected a generated x86-64 object}"
objects=()
for path in "$@"; do objects+=("$(realpath "$path")"); done
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
if [[ $(uname -sm) != "Linux x86_64" ]]; then
    echo "The expression runtime bridge requires x86-64 Linux" >&2
    exit 1
fi
work=$(mktemp -d target/expression-runtime-XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
source_file=${COIL_LANG:-../coil-lang}/examples/perf/$example.coil
"${COIL:-coil}" package --release --emit obj --auto-par off --fold-calls off \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" "$source_file" -o "$work/program.o"
python3 testing/runtime_symbols.py "$work/program.o" "$constructor" "$reader" > "$work/ids"
mapfile -t ids < "$work/ids"
[[ ${#ids[@]} == 2 && ${ids[0]} != "${ids[1]}" ]]
objcopy --globalize-symbol="${ids[0]}" --globalize-symbol="${ids[1]}" \
    --globalize-symbol=coil_native_alloc --globalize-symbol=coil_native_rc \
    "$work/program.o" "$work/exposed.o"
objcopy --weaken-symbol="${ids[0]}" --weaken-symbol="${ids[1]}" \
    "$work/exposed.o" "$work/runtime.o"
libs=(-Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
cc "$work/program.o" "${libs[@]}" -o "$work/native"
timeout 60 "$work/native" > "$work/checksum"
grep -Eq '^-?[0-9]+$' "$work/checksum"
cc "${bridge_flags[@]}" "-DBUILD_BODY=${ids[0]}" "-DEVAL_BODY=${ids[1]}" \
    "-DCONSTRUCTOR=$constructor" "-DREADER=$reader" -c tests/expression_runtime.S -o "$work/bridge.o"
for object in "${objects[@]}"; do
    cc "$work/bridge.o" "$object" "$work/runtime.o" "${libs[@]}" -o "$work/mixed"
    timeout 60 "$work/mixed" > "$work/result"
    diff -u "$work/checksum" "$work/result"
    echo "Mixed $constructor and $reader matched the native checksum $(cat "$work/checksum")"
done
