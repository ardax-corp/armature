#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
fixture=adapters/fixtures/integer.coil
floats=adapters/fixtures/floating.coil
picks=adapters/fixtures/select.coil
flags=adapters/fixtures/boolean.coil
mkdir -p target/optimized
for engine in native wasm; do
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$fixture" > "target/coil-$engine.txt"
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$floats" >> "target/coil-$engine.txt"
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$flags" >> "target/coil-$engine.txt"
    coil --engine "$engine" --fold-calls off --root "$stdlib" "$picks" >> "target/coil-$engine.txt"
done
coil package --release --fold-calls off --allow-read --root src --root interface --root adapters --root "$stdlib" \
    adapters/import.coil -o target/test-import
coil package --release --fold-calls off --root "$stdlib" "$fixture" -o target/coil-reference
functions=(choose series unpack split_words divide modulo left_shift product power sum difference negate right_shift)
objects=()
optimized=()
for name in "${functions[@]}" blend_steps guarded_scale ratio_or single_mix encode_single decode_single flag_check flag_flip flag_loop flag_test flag_cmp pick_int pick_float pick_bool; do
    case "$name" in
        blend_steps|guarded_scale|ratio_or|single_mix|encode_single|decode_single) source_file=$floats ;;
        pick_*) source_file=$picks ;;
        flag_*) source_file=$flags ;;
        *) source_file=$fixture ;;
    esac
    objects+=("target/$(uname -m)-$name.o")
    optimized+=("target/optimized/$(uname -m)-$name.o")
    coil dissect --fold-calls off --root "$stdlib" --fn "$name" "$source_file" > "target/$name.mir"
    for arch in x86_64 aarch64 riscv64; do
        target/test-import "$arch" "$name" "target/$name.mir" > "target/$arch-$name.o"
        target/test-import "$arch" "$name" "target/$name.mir" --optimize > "target/optimized/$arch-$name.o"
    done
done
target/test-import x86_64 series target/series.mir --unwind-tables --optimize > target/series-frames.o
readelf -wf target/series-frames.o > target/series-frames.txt
test "$(grep -c ' FDE ' target/series-frames.txt)" -eq 1
# Keep literal arithmetic in MIR even when the Coil frontend would fold it.
# An unreachable handler reference can disappear, a proven overflow must keep it.
cat >target/folded.mir <<'MIR'
=== mir ===
;; fn folded
func @folded(v0: i64) -> i64 {
bb0:
    v1 = iconst.i64 6
    v2 = iconst.i64 7
    v3 = imul v1, v2
    return v3
}
MIR
sed 's/iconst.i64 6$/iconst.i64 9223372036854775807/' target/folded.mir >target/overflow.mir
# Range analysis proves 6*7 safe during import, before optional graph
# optimization. Use a separate dead branch to exercise handler pruning.
cat >target/unreachable.mir <<'MIR'
=== mir ===
;; fn folded
func @folded(v0: i64) -> i64 {
bb0:
    v1 = bconst true
    brif v1, bb1, bb2
bb1:
    return v0
bb2:
    v2 = imul v0, v0
    return v2
}
MIR
for arch in x86_64 aarch64 riscv64; do
    for mode in plain optimized; do
        flags_opt=()
        if [[ $mode == optimized ]]; then flags_opt+=(--optimize); fi
        target/test-import "$arch" folded target/folded.mir report "${flags_opt[@]}" >target/folded.o
        nm -u target/folded.o >target/folded.undefined
        test ! -s target/folded.undefined
        target/test-import "$arch" folded target/overflow.mir report "${flags_opt[@]}" >target/overflow.o
        nm -u target/overflow.o | grep -q ' U report$'
    done
    target/test-import "$arch" folded target/unreachable.mir report >target/unreachable.o
    nm -u target/unreachable.o | grep -q ' U report$'
    target/test-import "$arch" folded target/unreachable.mir report --optimize >target/unreachable.o
    nm -u target/unreachable.o >target/unreachable.undefined
    test ! -s target/unreachable.undefined
done
# Retain literal divisors in MIR so the adapter itself sees each guard.
division=()
while read -r name op divisor; do
    cat >"target/$name.mir" <<MIR
=== mir ===
;; fn $name
func @$name(v0: i64) -> i64 {
bb0:
    v1 = iconst.i64 $divisor
    v2 = $op v0, v1
    return v2
}
MIR
    target/test-import "$(uname -m)" "$name" "target/$name.mir" report --optimize >"target/$name.o"
    division+=("target/$name.o")
done <<'DIVISORS'
by_zero idiv 0
by_negative_one idiv -1
mod_negative_one irem -1
by_eight idiv 8
mod_eight irem 8
DIVISORS
cc -std=c11 -O2 -Wall -Wextra -Werror tests/division.c "${division[@]}" -o target/division
target/division
# The binary reader compares these with the corresponding archive bodies.
for name in wrap_mix fits_product guarded_wrap square_root; do
    coil dissect --fold-calls off --root "$stdlib" --fn "$name" adapters/fixtures/numeric.coil >"target/$name.mir"
done
math=()
for name in power_of remainder_of power_mod; do
    coil dissect --fold-calls off --root "$stdlib" --fn "$name" adapters/fixtures/math_ops.coil >"target/$name.mir"
    target/test-import "$(uname -m)" "$name" "target/$name.mir" --libm --optimize >"target/$name.o"
    math+=("target/$name.o")
done
cc -std=c11 -O2 -Wall -Wextra -Werror tests/math_ops.c "${math[@]}" -lm -o target/math-test
target/math-test
# Exercise the public wrapper and its optional runtime dependency too.
scripts/coil-object.sh "$fixture" divide x86_64 target/divide-handler.o report
readelf -r target/divide-handler.o | grep ' report '
cc -std=c11 -O2 -Wall -Wextra -Werror tests/adapter.c "${objects[@]}" -o target/check-import
target/check-import > target/armature.txt
diff -u target/coil-native.txt target/armature.txt
diff -u target/coil-wasm.txt target/armature.txt
cc -std=c11 -O2 -Wall -Wextra -Werror tests/adapter.c "${optimized[@]}" -o target/optimized/check-import
target/optimized/check-import > target/optimized/armature.txt
diff -u target/armature.txt target/optimized/armature.txt
echo "Coil native, Coil wasm and Armature agree on $(wc -l < target/armature.txt) results"
