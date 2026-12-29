#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
fixture=adapters/fixtures/integer.coil
floats=adapters/fixtures/floating.coil
picks=adapters/fixtures/select.coil
flags=adapters/fixtures/boolean.coil
mkdir -p target
for engine in native wasm; do
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$fixture" > "target/coil-$engine.txt"
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$floats" >> "target/coil-$engine.txt"
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$flags" >> "target/coil-$engine.txt"
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$picks" >> "target/coil-$engine.txt"
done
coil package --release --fold-calls off --allow-read --root src --root adapters --root "$stdlib" \
    adapters/import.coil -o target/test-import
coil package --release --fold-calls off --root "$stdlib" "$fixture" -o target/coil-reference
functions=(choose series unpack split_words divide modulo left_shift product power sum difference negate right_shift)
objects=()
for name in "${functions[@]}" blend_steps guarded_scale ratio_or flag_check flag_flip flag_loop flag_test flag_cmp pick_int pick_float pick_bool; do
    case "$name" in
        blend_steps|guarded_scale|ratio_or) source_file=$floats ;;
        pick_*) source_file=$picks ;;
        flag_*) source_file=$flags ;;
        *) source_file=$fixture ;;
    esac
    objects+=("target/$(uname -m)-$name.o")
    coil dissect --fold-calls off --root "$stdlib" --fn "$name" "$source_file" > "target/$name.mir"
    for arch in x86_64 aarch64 riscv64; do
        target/test-import "$arch" "$name" "target/$name.mir" > "target/$arch-$name.o"
    done
done
# Exercise the public wrapper and its optional runtime dependency too.
scripts/coil-object.sh "$fixture" divide x86_64 target/divide-handler.o report
readelf -r target/divide-handler.o | grep ' report '
cc -std=c11 -O2 -Wall -Wextra -Werror tests/adapter.c "${objects[@]}" -o target/adapter
target/adapter > target/armature.txt
diff -u target/coil-native.txt target/armature.txt
diff -u target/coil-wasm.txt target/armature.txt
echo "Coil native, Coil wasm and Armature agree on $(wc -l < target/armature.txt) results"
