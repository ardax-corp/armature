#!/usr/bin/env bash
# Run Coil's original tree benchmark, replacing both the constructor
# and the evaluator together in each mixed executable.
set -euo pipefail
example=enum_payload_walk
constructor=build
reader=eval
bridge_flags=()
helpers=()
extra=()
case ${1:-} in
    --tree-words|--build-words|--region-words)
        example=binary_trees
        constructor=bottom_up
        reader='item_check$words'
        if [[ $1 == --build-words ]]; then
            constructor='bottom_up$words'
            bridge_flags+=(-DBUILD_WORDS)
        elif [[ $1 == --region-words ]]; then
            constructor='bottom_up$region$words'
            bridge_flags+=(-DBUILD_WORDS -DREGION_WORDS)
            helpers+=(tests/region_runtime.c)
            extra+=('bottom_up$words')
        fi
        shift
        ;;
esac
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
if [[ $constructor == 'bottom_up$region$words' ]]; then
    "${ARMATURE_EMIT:-target/armature-emit}" x86_64 --region-runtime >"$work/arena.o"
    helpers+=("$work/arena.o")
fi
source_file=${COIL_LANG:-../coil-lang}/examples/perf/$example.coil
"${COIL:-coil}" package --release --emit obj --auto-par off --fold-calls off \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" "$source_file" -o "$work/program.o"
python3 testing/runtime_symbols.py "$work/program.o" "$constructor" "$reader" "${extra[@]}" > "$work/ids"
mapfile -t ids < "$work/ids"
[[ ${#ids[@]} == $((2 + ${#extra[@]})) && ${ids[0]} != "${ids[1]}" ]]
if (( ${#extra[@]} )); then
    [[ ${ids[2]} != "${ids[0]}" && ${ids[2]} != "${ids[1]}" ]]
    bridge_flags+=("-DHEAP_BODY=${ids[2]}")
fi
objcopy "${ids[@]/#/--globalize-symbol=}" \
    --globalize-symbol=coil_native_alloc --globalize-symbol=coil_native_rc \
    "$work/program.o" "$work/exposed.o"
objcopy "${ids[@]/#/--weaken-symbol=}" "$work/exposed.o" "$work/runtime.o"
libs=(-Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
cc "$work/program.o" "${libs[@]}" -o "$work/native"
timeout 60 "$work/native" > "$work/checksum"
grep -Eq '^-?[0-9]+$' "$work/checksum"
cc "${bridge_flags[@]}" "-DBUILD_BODY=${ids[0]}" "-DEVAL_BODY=${ids[1]}" \
    "-DCONSTRUCTOR=$constructor" "-DREADER=$reader" -c tests/expression_runtime.S -o "$work/bridge.o"
for object in "${objects[@]}"; do
    cc -O2 -Wall -Wextra -Werror "${helpers[@]}" "$work/bridge.o" "$object" "$work/runtime.o" "${libs[@]}" -o "$work/mixed"
    timeout 60 "$work/mixed" > "$work/result"
    diff -u "$work/checksum" "$work/result"
    echo "Mixed $constructor and $reader matched the native checksum $(cat "$work/checksum")"
done
