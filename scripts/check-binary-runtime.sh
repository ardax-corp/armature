#!/usr/bin/env bash
# Link an Armature bottom_up,item_check object to Coil's actual RC heap.
set -euo pipefail
: "${1:?expected a generated x86-64 binary trees object}"
objects=()
for path in "$@"; do objects+=("$(realpath "$path")"); done
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
if [[ $(uname -sm) != "Linux x86_64" ]]; then
    echo "The binary trees runtime bridge requires x86-64 Linux" >&2
    exit 1
fi
work=$(mktemp -d target/binary-runtime-XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
source_file=${COIL_LANG:-../coil-lang}/examples/perf/binary_trees.coil
"${COIL:-coil}" package --release --emit obj --auto-par off --fold-calls off \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" "$source_file" -o "$work/program.o"
id=$(python3 testing/runtime_symbols.py "$work/program.o" main)
objcopy --globalize-symbol="$id" --globalize-symbol=coil_native_alloc \
    --globalize-symbol=coil_native_rc "$work/program.o" "$work/exposed.o"
objcopy --weaken-symbol="$id" "$work/exposed.o" "$work/runtime.o"
libs=(-Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc)
cc "$work/program.o" "${libs[@]}" -o "$work/native"
timeout 60 "$work/native" > "$work/checksum"
for object in "${objects[@]}"; do
    cc -O2 -Wall -Wextra -Werror "-DBINARY_MAIN=$id" tests/binary_runtime.S \
        tests/binary_runtime.c "$object" "$work/runtime.o" "${libs[@]}" -o "$work/mixed"
    timeout 60 "$work/mixed" > "$work/result"
    echo "Armature binary trees $(cat "$work/checksum")" | diff -u - "$work/result"
    cat "$work/result"
done
