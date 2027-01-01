#!/usr/bin/env bash
# Integration checks for the optional archive driver. Run build-archive.sh first.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
work=$(mktemp -d target/archive-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
driver=scripts/archive-object.sh
coil --root interface --root adapters --root src --root "$stdlib" --fold-calls off \
    testing/capture_slots.coil -- "$(uname -m)" > "$work/slots.o"
cc -shared "$work/slots.o" -o "$work/slots.so"
python3 testing/capture_slots.py "$work/slots.so"
# Keep the option producers in this group for tag verification. Resolve
# the integer and Boolean tuple providers in a separate object.
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/pairs.coil -o "$work/pairs.ccoil"
roots=chosen,read_or,distance,difference,combine_pair,reversed
"$driver" "$work/pairs.ccoil" --closure "$roots,check_flags,flag_or,mark_word,number_flag" \
    "$(uname -m)" "$work/pair-calls.o" --import @values values i64+f64,i64,f64 \
    --import @swap_flags swap_flags bool+bool,bool,bool \
    --import @flagged_number flagged_number bool+f64,f64,bool \
    --debug-lines --unwind-tables --optimize
"$driver" "$work/pairs.ccoil" values,swap_flags,flagged_number "$(uname -m)" "$work/pair-values.o"
cc -O2 -Wall -Wextra -Werror tests/pairs.c "$work/pair-calls.o" "$work/pair-values.o" -o "$work/pairs"
"$work/pairs"
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/words.coil -o "$work/words.ccoil"
python3 testing/word_results.py "$work"
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/range_guards.coil -o "$work/range.ccoil"
input=$work/input.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/group.coil -o "$input"
"$driver" "$input" --list > "$work/entries"
label() {
    awk -F '\t' -v name="$1" '$2 == name { print $1; seen++ } END { if (seen != 1) exit 1 }' "$work/entries"
}
base=$(label bump_base)
pick=$(label weighted_pick)
deps=$work/deps.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/dependencies.coil -o "$deps"
"$driver" "$deps" --list > "$work/entries"
leaf=$(label shared_leaf)
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/clock_calls.coil -o "$work/clock.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-memory adapters/fixtures/raw.coil -o "$work/raw.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/externs.coil -o "$work/externs.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/extern32.coil -o "$work/extern32.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/extern_bool.coil -o "$work/extern-bool.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/extern_void.coil -o "$work/extern-void.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/extern_integers.coil -o "$work/extern-integers.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/extern_ptr.coil -o "$work/extern-ptr.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc adapters/fixtures/statics.coil -o "$work/statics.ccoil"
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/math_ops.coil -o "$work/math.ccoil"
python3 testing/externs.py "$work"
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/overloads.coil -o "$work/overloads.ccoil"
python3 testing/overloads.py "$work"
callbacks=$work/callbacks.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/callbacks.coil -o "$callbacks"
"$driver" "$callbacks" --list > "$work/entries"
relay=$(label relay_word)
choose=$(label choose_amount)
contract=(--callback relay_word 1 apply_word i64,i64,i64
          --callback choose_amount 1 test_word bool,i64,i64
          --callback choose_amount 2 apply_amount f64,i64,f64,i64)
choices=$work/choices.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/choices.coil -o "$choices"
"$driver" "$choices" --list > "$work/entries"
bump=$(label bump)
decrease=$(label decrease)
captures=$work/captures.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/captures.coil -o "$captures"
"$driver" "$captures" --list > "$work/entries"
lambda=$(awk '$2 ~ /^captured::<lambda@/ { print $2 }' "$work/entries")
entry=$(label "$lambda")
two=$work/two.ccoil
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/two_captures.coil -o "$two"
dispatch=(invoke_capture i64,i64,i64 --callback apply_twice 0 invoke_capture i64,i64,i64)
capture_args=(--capture "$entry" "${dispatch[@]}")
receivers=(--callback pick_word 1 invoke_choice i64,i64,i64
             --callback pick_word 2 invoke_choice i64,i64,i64
             --callback pick_loop 1 invoke_choice i64,i64,i64
             --callback pick_loop 2 invoke_choice i64,i64,i64)
choice_args=(--function "$bump" 11 invoke_choice i64,i64,i64
             --function "$decrease" 22 invoke_choice i64,i64,i64 "${receivers[@]}")
"$driver" "$two" --list > "$work/entries"
mapfile -t targets < <(awk '$2 ~ /^two::<lambda@/ {print $1}' "$work/entries")
[[ ${#targets[@]} == 2 ]]
for fixture in iteration carried factory retained; do
    coil compile --root "$stdlib" --fold-calls off --auto-par off \
        "adapters/fixtures/$fixture.coil" -o "$work/$fixture.ccoil"
done
factory_args=(
    --factory adder invoke_add i64,i64,i64 --factory adjust invoke_add i64,i64,i64
    --factory pick_op invoke_pick i64,i64,i64 --factory joined invoke_pick i64,i64,i64
    --factory nested invoke_pick i64,i64,i64
)
wrapper_args=(--forward-factory preset configured --forward-factory configured nested)
for arch in x86_64 aarch64 riscv64; do
    "$driver" "$work/retained.ccoil" choose_text,sign_text "$arch" "$work/retained.o" \
        --retain-return retain_text
    "$driver" "$work/factory.ccoil" --closure combine,rolling,run_choice "$arch" "$work/factory.o" \
        "${factory_args[@]}" "${wrapper_args[@]}"
    "$driver" "$work/factory.ccoil" --closure adder,adjust,pick_op,joined,nested "$arch" \
        "$work/factories.o" "${factory_args[@]}"
    "$driver" "$work/factory.ccoil" --closure combine,rolling,run_choice "$arch" \
        "$work/uses.o" "${wrapper_args[@]}" \
        --import-factory @adder adder i64,i64,i64 2 invoke_add i64,i64,i64 \
        --import-factory @adjust adjust i64,f64,bool,i64 3 invoke_add i64,i64,i64 \
        --import-factory @pick_op pick_op i64,bool,i64,i64,i64 3 invoke_pick i64,i64,i64 \
        --import-factory @joined joined i64,bool,i64,i64,i64 3 invoke_pick i64,i64,i64 \
        --import-factory @nested nested i64,i64,i64,i64,i64 4 invoke_pick i64,i64,i64
    "$driver" "$work/carried.ccoil" --closure run_carried,run_lag "$arch" "$work/carried.o" \
        --callback consume 0 invoke_old i64,i64,i64 \
        --capture-in carried invoke_old i64,i64,i64 --capture-in lag invoke_old i64,i64,i64 \
        --capture-in run_carried invoke_old i64,i64,i64 --capture-in run_lag invoke_old i64,i64,i64
    "$driver" "$work/iteration.ccoil" --closure repeated "$arch" "$work/iteration.o" \
        --callback visit 0 invoke_i i64,i64,i64 --capture-in repeated invoke_i i64,i64,i64
    "$driver" "$two" --closure two "$arch" "$work/two.o" \
        --callback apply 0 invoke_two i64,i64,i64 \
        --capture-all-in two invoke_two i64,i64,i64
    "$driver" "$two" --closure two "$arch" "$work/manual.o" \
        --callback apply 0 invoke_two i64,i64,i64 \
        --capture "${targets[0]}" invoke_two i64,i64,i64 \
        --capture "${targets[1]}" invoke_two i64,i64,i64
    cmp "$work/manual.o" "$work/two.o"
    "$driver" "$captures" --closure captured "$arch" "$work/captures.o" \
        --capture-in captured "${dispatch[@]}"
    "$driver" "$captures" "captured,$lambda,apply_twice" "$arch" "$work/manual.o" "${capture_args[@]}"
    cmp "$work/manual.o" "$work/captures.o"
    "$driver" "$captures" "captured,$lambda,apply_twice" "$arch" "$work/by-name.o" \
        --capture "@$lambda" "${dispatch[@]}"
    cmp "$work/by-name.o" "$work/captures.o"
    "$driver" "$choices" --closure named_choice,pick_loop "$arch" "$work/choices.o" \
        --function @bump 11 invoke_choice i64,i64,i64 \
        --function @decrease 22 invoke_choice i64,i64,i64 "${receivers[@]}"
    "$driver" "$choices" named_choice,pick_loop,bump,decrease,pick_word "$arch" "$work/manual.o" "${choice_args[@]}"
    cmp "$work/manual.o" "$work/choices.o"
    # Imported function values stop traversal just like imported direct calls.
    "$driver" "$choices" --closure named_choice,pick_loop "$arch" "$work/imported.o" \
        "${choice_args[@]}" --import @bump bump i64,i64
    "$driver" "$choices" named_choice,pick_loop,decrease,pick_word "$arch" "$work/manual.o" \
        "${choice_args[@]}" --import "$bump" bump i64,i64
    cmp "$work/manual.o" "$work/imported.o"
    "$driver" "$callbacks" --closure bump,scale,positive,chain_word,relay_amount "$arch" "$work/callbacks.o" \
        --callback compose_word 0 apply_word i64,i64,i64 "${contract[@]}"
    "$driver" "$callbacks" --closure chain_word,relay_amount "$arch" "$work/consumer.o" \
        "${contract[@]}" --import "$relay" relay_word i64,i64,i64 \
        --import "$choose" choose_amount f64,i64,i64,i64,f64
    "$driver" "$callbacks" --closure bump,scale,positive,relay_word,choose_amount "$arch" "$work/dispatch-provider.o" \
        "${contract[@]}" --callback compose_word 0 apply_word i64,i64,i64
    "$driver" "$input" --closure weighted_total "$arch" "$work/debug-group.o" --optimize --debug-lines --unwind-tables
    "$driver" "$deps" --closure combined "$arch" "$work/debug-deps.o" --debug-lines
    for mode in plain optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        # Preserve the possible count of 64, even without optional passes.
        for name in bounded_shift fallible_shift; do
            "$driver" "$work/range.ccoil" "$name" "$arch" "$work/range.o" report_range "${flags[@]}" --debug-lines
            readelf -rW "$work/range.o" > "$work/range-relocs"
            expected=0
            if [[ $name == fallible_shift ]]; then expected=1; fi
            test "$(grep -c ' report_range ' "$work/range-relocs")" -eq "$expected"
        done
        "$driver" "$captures" --closure apply_twice,captured "$arch" "$work/debug-callback.o" \
            "${flags[@]}" "${capture_args[@]}" --debug-lines
        # Link against the fixture's zero-argument integer function.
        "$driver" "$work/clock.ccoil" read_elapsed "$arch" "$work/debug-clock.o" \
            "${flags[@]}" --host 122 bump_base i64 --debug-lines
        "$driver" "$work/raw.ccoil" move_range "$arch" "$work/debug-inline.o" \
            "${flags[@]}" --allow-memory --debug-lines
        "$driver" "$work/raw.ccoil" move_twice "$arch" "$work/debug-copy.o" \
            "${flags[@]}" --allow-memory --host 280 move_range i64,i64,i64,i64 --debug-lines
        "$driver" "$work/math.ccoil" power_of,remainder_of,power_mod "$arch" "$work/math.o" \
            "${flags[@]}" --libm --debug-lines --unwind-tables
        readelf -rW "$work/math.o" > "$work/math-relocs"
        for symbol in pow fmod; do
            test "$(grep -c " $symbol " "$work/math-relocs")" -eq 2
        done
        readelf -wL "$work/math.o" > "$work/math-lines"
        grep -Eq 'math_ops.coil +16 ' "$work/math-lines"
        "$driver" "$work/math.ccoil" power_of "$arch" "$work/custom-power.o" \
            "${flags[@]}" --host 110 my_power f64,f64,f64 --debug-lines
        readelf -rW "$work/custom-power.o" | grep ' my_power ' >/dev/null
        "$driver" "$work/externs.ccoil" weight "$arch" "$work/externs.o" "${flags[@]}" \
            --extern labs labs i64,i64 --extern fabs fabs f64,f64 --debug-lines --unwind-tables
        readelf -rW "$work/externs.o" > "$work/extern-relocs"
        for symbol in labs fabs; do
            grep -q " $symbol " "$work/extern-relocs"
        done
        "$driver" "$work/extern32.ccoil" copy_sign,scale_two,exponent "$arch" "$work/extern32.o" \
            "${flags[@]}" --extern copysignf copysignf f32,f32,f32 --extern ldexpf ldexpf f32,f32,i32 \
            --extern ilogbf ilogbf i32,f32 --debug-lines --unwind-tables
        readelf -rW "$work/extern32.o" > "$work/extern-relocs"
        for symbol in copysignf ldexpf ilogbf; do
            grep -q " $symbol " "$work/extern-relocs"
        done
        "$driver" "$work/extern-integers.ccoil" wrap_int8,wrap_int16,wrap_uint8,wrap_uint16,wrap_uint32,wrap_uint64 \
            "$arch" "$work/extern-integers.o" "${flags[@]}" --debug-lines --unwind-tables \
            --extern step_int8 step_int8 i8,i8 --extern step_int16 step_int16 i16,i16 \
            --extern step_uint8 step_uint8 u8,u8 --extern step_uint16 step_uint16 u16,u16 \
            --extern step_uint32 step_uint32 u32,u32 --extern step_uint64 step_uint64 u64,u64
        "$driver" "$work/statics.ccoil" bump,reset_to,set_scale,toggle "$arch" "$work/context.o" \
            --coil-unwind report_slot --coil-static 0 i64 --coil-static 1 f64 --coil-static 2 bool \
            "${flags[@]}" --unwind-tables 2>"$work/context-sites" || { cat "$work/context-sites" >&2; exit 1; }
        test "$(wc -l < "$work/context-sites")" -eq 10
        "$driver" "$work/statics.ccoil" bump "$arch" "$work/raw-slot.o" --coil-rc --coil-static 0 i64 "${flags[@]}"
        static_args=(--static 0 shared_counter i64 --static 1 shared_scale f64 --static 2 shared_enabled bool
                     --extern labs labs i64,i64 --unwind-tables)
        "$driver" "$work/statics.ccoil" bump,reset_to,set_scale,toggle,magnitude "$arch" "$work/statics.o" \
            "${flags[@]}" "${static_args[@]}" --debug-lines
        "$driver" "$work/statics.ccoil" bump,reset_to,set_scale,toggle,magnitude "$arch" "$work/plain-statics.o" \
            "${flags[@]}" "${static_args[@]}"
        "$driver" "$work/statics.ccoil" bump,reset_to,set_scale,toggle,magnitude "$arch" "$work/snapshot.o" \
            "${flags[@]}" --snapshot-statics demo_ --extern labs labs i64,i64 --debug-lines --unwind-tables
        nm --defined-only "$work/snapshot.o" > "$work/snapshot-symbols"
        test "$(grep -c ' D demo_[012]$' "$work/snapshot-symbols")" -eq 3
        readelf -rW "$work/statics.o" > "$work/static-relocs"
        for symbol in shared_counter shared_scale shared_enabled labs; do
            grep -q " $symbol " "$work/static-relocs"
        done
        "$driver" "$work/extern-ptr.ccoil" lookup,read_offset "$arch" "$work/extern-ptr.o" \
            "${flags[@]}" --allow-memory --debug-lines --unwind-tables \
            --extern offset_cell offset_cell ptr,ptr,i64 --extern first_cell first_cell ptr \
            --extern read_cell read_cell i32,ptr
        "$driver" "$work/extern-bool.ccoil" flag,word,negative "$arch" "$work/extern-bool.o" \
            "${flags[@]}" --extern choose_flag read_byte bool,bool,i64 --extern choose_word read_word i32,bool,i64 \
            --extern test_double below_zero bool,f64 --debug-lines --unwind-tables
        "$driver" "$work/extern-void.ccoil" send_event "$arch" "$work/extern-void.o" \
            "${flags[@]}" --extern observe observe void,i64,f64 --extern signal_done signal_done void \
            --debug-lines --unwind-tables
        if [[ $arch == "$(uname -m)" ]]; then
            cc -std=c11 -O2 -Wall -Wextra -Werror tests/math_ops.c "$work/math.o" -lm -o "$work/math"
            "$work/math"
            cc -O2 tests/extern_integers.c "$work/extern-integers.o" -o "$work/extern-integers"
            "$work/extern-integers"
            cc -O2 tests/context_statics.c "$work/context.o" -o "$work/context"
            "$work/context"
            cc -O2 tests/statics.c "$work/statics.o" -o "$work/statics"
            "$work/statics"
            cc -O2 -DSNAPSHOT tests/statics.c "$work/snapshot.o" -o "$work/snapshot"
            "$work/snapshot"
            cc -O2 tests/extern_ptr.c "$work/extern-ptr.o" -o "$work/extern-ptr"
            "$work/extern-ptr"
            cc tests/extern_void.c "$work/extern-void.o" -o "$work/extern-void"
            "$work/extern-void"
            cc tests/extern_bool.c "$work/extern-bool.o" -o "$work/extern-bool"
            "$work/extern-bool"
            cc tests/extern32.c "$work/extern32.o" -lm -o "$work/extern32"
            "$work/extern32"
            cc tests/externs.c "$work/externs.o" -lm -o "$work/externs"
            "$work/externs"
        fi
        flags+=(--import "$leaf" shared_leaf i64,i64)
        "$driver" "$deps" twice "$arch" "$work/debug-twice.o" "${flags[@]}" --debug-lines
        "$driver" "$deps" twice "$arch" "$work/plain-twice.o" "${flags[@]}"
        python3 testing/debug_lines.py "$work" "$arch"
    done
    "$driver" "$input" weighted_pick,weighted_total,bump_base "$arch" "$work/group.o" --unwind-tables
    readelf -wf "$work/group.o" > "$work/frames"
    test "$(grep -c ' FDE ' "$work/frames")" -eq 3
    "$driver" "$input" weighted_total "$arch" "$work/caller.o" \
        --import "$base" bump_base i64 --import "$pick" weighted_pick f64,bool,f64,i64
    "$driver" "$input" bump_base,weighted_pick "$arch" "$work/provider.o"
    "$driver" "$input" --closure weighted_total "$arch" "$work/partial.o" \
        --import "$pick" weighted_pick f64,bool,f64,i64
    "$driver" "$input" weighted_total,bump_base "$arch" "$work/manual.o" \
        --import "$pick" weighted_pick f64,bool,f64,i64
    cmp "$work/manual.o" "$work/partial.o"
    # Both branches share a recursive leaf. Include it once, after its callers.
    "$driver" "$deps" --closure combined "$arch" "$work/closure.o"
    "$driver" "$deps" combined,left_branch,right_branch,shared_leaf "$arch" "$work/manual.o"
    cmp "$work/manual.o" "$work/closure.o"
    "$driver" "$deps" --closure combined,left_branch "$arch" "$work/multiple.o"
    cmp "$work/manual.o" "$work/multiple.o"
    readelf -rW "$work/caller.o" > "$work/relocs"
    grep -q ' weighted_pick ' "$work/relocs"
    grep -q ' bump_base ' "$work/relocs"
    if [[ $arch == "$(uname -m)" ]]; then
        cc -DRETAINED_MAIN tests/retained.c "$work/retained.o" -o "$work/test-retained"
        "$work/test-retained" > "$work/retained.txt"
        cc -DFACTORY_MAIN tests/factory.c "$work/factory.o" -o "$work/test-factory"
        "$work/test-factory" > "$work/factory.txt"
        cc -DFACTORY_MAIN tests/factory.c "$work/uses.o" "$work/factories.o" -o "$work/test-split"
        "$work/test-split" > "$work/split.txt"
        cmp "$work/factory.txt" "$work/split.txt"
        cc -DCARRIED_MAIN tests/carried.c "$work/carried.o" -o "$work/test-carried"
        "$work/test-carried" > "$work/carried.txt"
        cc -DITERATION_MAIN tests/iteration.c "$work/iteration.o" -o "$work/test-iteration"
        "$work/test-iteration" > "$work/iteration.txt"
        cc -DTWO_MAIN tests/two_captures.c "$work/two.o" -o "$work/test-two"
        "$work/test-two" > "$work/two.txt"
        cc -DCAPTURES_MAIN tests/captures.c "$work/captures.o" -o "$work/captures"
        "$work/captures" > "$work/captures.txt"
        cc -DCHOICES_MAIN tests/choices.c "$work/choices.o" -o "$work/choices"
        "$work/choices" > "$work/choices.txt"
        cc -DDISPATCH_MAIN tests/dispatch.c "$work/callbacks.o" -o "$work/dispatch"
        "$work/dispatch" > "$work/dispatch.txt"
        cc -DDISPATCH_MAIN tests/dispatch.c "$work/consumer.o" "$work/dispatch-provider.o" -o "$work/split-dispatch"
        "$work/split-dispatch" > "$work/split-dispatch.txt"
        cmp "$work/dispatch.txt" "$work/split-dispatch.txt"
        cat > "$work/check.c" <<'C'
extern long combined(long);
extern double weighted_total(long, double);
int main(void) {
    if (combined(4) != 21 || combined(-1) != 9) return 1;
    return weighted_total(2, 1.5) != 20.5 || weighted_total(-2, 3.5) != 3.5;
}
C
        cc -g "$work/check.c" "$work/debug-deps.o" "$work/debug-group.o" -o "$work/debug-native"
        "$work/debug-native"
        if command -v gdb >/dev/null; then
            DEBUGINFOD_URLS= gdb -nx -batch -ex 'info line adapters/fixtures/group.coil:19' \
                "$work/debug-native" > "$work/line"
            grep -q 'weighted_total+' "$work/line"
        fi
        cc "$work/check.c" "$work/closure.o" "$work/group.o" -o "$work/group"
        "$work/group"
        cc "$work/check.c" "$work/closure.o" "$work/caller.o" "$work/provider.o" -o "$work/split"
        "$work/split"
    fi
done
# Failure paths must not publish partial output.
cp "$work/group.o" "$work/existing.o"
reject() {
    local archive=$1 pattern=$2
    shift 2
    if "$driver" "$archive" "$@" 2> "$work/error"; then
        echo "unexpected success for $*" >&2
        exit 1
    fi
    grep -q "$pattern" "$work/error" || { cat "$work/error" >&2; exit 1; }
    cmp "$work/group.o" "$work/existing.o"
}
coil compile --root "$stdlib" --fold-calls off --auto-par off -g0 adapters/fixtures/group.coil -o "$work/stripped.ccoil"
for platform in x86_64-macos aarch64-macos x86_64-windows; do
    "$driver" "$input" --closure weighted_total "$platform" "$work/group-platform.o" --optimize --unwind-tables
    grep -aq weighted_total "$work/group-platform.o"
    "$driver" "$work/statics.ccoil" bump "$platform" "$work/one-slot.o" --debug-lines --snapshot-statics demo_
    grep -aq demo_0 "$work/one-slot.o"
    if grep -aqE 'demo_[12]' "$work/one-slot.o"; then exit 1; fi
    "$driver" "$input" --closure weighted_total "$platform" "$work/group-platform.o" \
        --optimize --unwind-tables --debug-lines
    if [[ $platform == *-macos ]]; then
        python3 testing/macho_lines.py "$work/group-platform.o" "$platform"
    else
        "$driver" "$deps" --closure combined "$platform" "$work/deps-platform.o" --debug-lines
        python3 testing/coff_lines.py "$work"
    fi
    reject "$input" 'Coil runtime bindings require Linux' bump_base "$platform" "$work/existing.o" --coil-rc
done
reject "$work/statics.ccoil" 'identifier prefix' bump x86_64 "$work/existing.o" --snapshot-statics 1bad
reject "$work/statics.ccoil" 'cannot combine' bump x86_64 "$work/existing.o" --static 0 cell i64 --snapshot-statics demo_
reject "$work/statics.ccoil" 'expected --snapshot-statics' bump x86_64 "$work/existing.o" --snapshot-statics a --snapshot-statics b
coil compile --root "$stdlib" --fold-calls off --auto-par off adapters/fixtures/snapshots.coil -o "$work/snapshots.ccoil"
"$driver" "$work/snapshots.ccoil" swap_bias,swap_origin x86_64 "$work/signed.o" --snapshot-statics example_
objcopy -O binary --only-section=.data "$work/signed.o" "$work/signed.bin"
python3 -c 'import struct,sys; assert open(sys.argv[1],"rb").read() == struct.pack("<qd", -17, -0.0)' "$work/signed.bin"
reject "$work/snapshots.ccoil" 'static slot 2' started_at x86_64 "$work/existing.o" --snapshot-statics example_
for arch in x86_64 aarch64 riscv64 riscv64+v aarch64-macos x86_64-macos x86_64-windows; do
    "$driver" "$work/snapshots.ccoil" --closure started_at,elapsed_seconds,swap_bias,swap_origin \
        "$arch" "$work/startup.o" --startup demo_ --host 122 test_clock i64 \
        --debug-lines --unwind-tables --optimize
    grep -aq demo_init "$work/startup.o"
    if [[ $arch == "$(uname -m)" ]]; then
        cc -std=c11 -O2 -Wall -Wextra -Werror tests/startup.c "$work/startup.o" -o "$work/startup"
        "$work/startup"
    fi
done
reject "$work/snapshots.ccoil" 'requires --closure' started_at x86_64 "$work/existing.o" --startup demo_
reject "$work/snapshots.ccoil" 'unsupported MIR host 122' --closure started_at x86_64 "$work/existing.o" --startup demo_
reject "$work/snapshots.ccoil" 'expected --snapshot-statics' --closure started_at x86_64 "$work/existing.o" --snapshot-statics s --startup d
# The compiler normally groups initializer stores inside __module_setup.
# Exercise direct Init steps and a late Restore with the same real bodies.
direct='started_at,elapsed_seconds,swap_bias,swap_origin,__static_init$started,__static_init$elapsed,__static_init$positive,__static_init$seconds'
target/archive-build/debug/armature-select "$work/snapshots.ccoil" "$direct" > "$work/direct.cnmir"
cat > "$work/direct.map" <<'STEPS'
0	demo_0	i64	zero
1	demo_1	f64	zero
2	demo_2	i64	zero
3	demo_3	i64	zero
4	demo_4	bool	zero
5	demo_5	f64	zero
startup	demo_init
init	4	2
init	5	3
init	6	4
init	7	5
restore	-17	0
restore	-9223372036854775808	1
STEPS
target/armature-emit "$(uname -m)" "$direct" "$work/direct.cnmir" --snapshot-map "$work/direct.map" \
    --host 122 test_clock i64 > "$work/direct.o"
cc -O2 tests/startup.c "$work/direct.o" -o "$work/direct"
"$work/direct"
coil compile --root "$stdlib" --fold-calls off --auto-par off --allow-libc \
    adapters/fixtures/startup_ffi.coil -o "$work/start-ffi.ccoil"
ffi_start=(--extern labs distance_abs i64,i64 --startup demo_ --host 122 ticks i64
           --extern fabs interval_abs f64,f64 --debug-lines --unwind-tables)
for arch in x86_64 aarch64 riscv64 riscv64+v aarch64-macos x86_64-macos x86_64-windows; do
    "$driver" "$work/start-ffi.ccoil" --closure distance,interval "$arch" \
        "$work/start-ffi.o" "${ffi_start[@]}" --optimize
    for symbol in demo_init distance_abs interval_abs ticks; do
        grep -aq "$symbol" "$work/start-ffi.o"
    done
    if [[ $arch == "$(uname -m)" ]]; then
        cc -std=c11 -O2 -Wall -Wextra -Werror tests/startup_ffi.c "$work/start-ffi.o" -o "$work/start-ffi"
        "$work/start-ffi"
        nm -u "$work/start-ffi.o" | awk '{ print $NF }' | sort > "$work/ffi-imports"
        printf '%s\n' distance_abs interval_abs ticks | diff -u - "$work/ffi-imports"
    fi
done
# A loader-only setup leaves an empty, callable initialization entry.
"$driver" "$work/externs.ccoil" --closure weight x86_64 "$work/weight.o" \
    --startup demo_ --extern labs labs i64,i64 --extern fabs fabs f64,f64
nm "$work/weight.o" > "$work/weight-symbols"
grep -q ' T demo_init$' "$work/weight-symbols"
cc -O2 -DSTARTUP tests/externs.c "$work/weight.o" -lm -o "$work/check-weight"
"$work/check-weight"
reject "$work/start-ffi.ccoil" 'requires --extern for "fabs"' --closure distance x86_64 "$work/existing.o" \
    --startup demo_ --host 122 ticks i64 --extern labs labs i64,i64
reject "$work/start-ffi.ccoil" 'unsupported MIR host 122' --closure distance,interval x86_64 "$work/existing.o" \
    --startup demo_ --extern labs labs i64,i64 --extern fabs fabs f64,f64
reject "$work/math.ccoil" 'requires --libm' power_of x86_64 "$work/existing.o"
reject "$work/math.ccoil" 'MIR call signature mismatch' remainder_of x86_64 "$work/existing.o" --host 132 wrong f64,i64,i64
reject "$work/math.ccoil" 'duplicate MIR host binding' power_of x86_64 "$work/existing.o" --libm --host 110 wrong f64,f64,f64
reject "$input" 'unknown architecture' bump_base riscv64-windows "$work/existing.o"
reject "$work/stripped.ccoil" 'no recorded source lines' --closure weighted_total x86_64 "$work/existing.o" --debug-lines
reject "$input" 'repeated --debug-lines' bump_base x86_64 "$work/existing.o" --debug-lines --debug-lines
reject "$work/clock.ccoil" 'unsupported MIR host 122)' read_elapsed x86_64 "$work/existing.o" --debug-lines
reject "$work/statics.ccoil" 'invalid option --coil-static' bump x86_64 "$work/existing.o" --coil-static 0 i64
reject "$work/statics.ccoil" 'unbound MIR static slot 0' bump x86_64 "$work/existing.o" --coil-rc
reject "$work/statics.ccoil" 'MIR static store type mismatch' reset_to x86_64 "$work/existing.o" --coil-rc --coil-static 0 bool
reject "$work/statics.ccoil" 'invalid or duplicate MIR static binding' bump x86_64 "$work/existing.o" \
    --coil-rc --coil-static 0 i64 --coil-static 0 i64
reject "$work/statics.ccoil" 'unbound MIR static slot 0' bump x86_64 "$work/existing.o"
reject "$work/statics.ccoil" 'MIR static store type mismatch' reset_to x86_64 "$work/existing.o" --static 0 total bool
reject "$work/statics.ccoil" 'MIR static load type mismatch' set_scale x86_64 "$work/existing.o" --static 1 scale i64
reject "$work/statics.ccoil" 'invalid or duplicate MIR static binding' bump x86_64 "$work/existing.o" \
    --static 0 total i64 --static 1 total f64
reject "$work/statics.ccoil" 'invalid or duplicate MIR static binding' bump x86_64 "$work/existing.o" \
    --static 0 total i64 --static 0 tally i64
reject "$work/statics.ccoil" 'MIR static aliases a function' bump x86_64 "$work/existing.o" --static 0 bump i64
reject "$work/statics.ccoil" 'MIR static aliases a function' magnitude x86_64 "$work/existing.o" \
    --static 0 labs i64 --extern labs labs i64,i64
reject "$work/statics.ccoil" 'MIR static slot aliases extern handle' magnitude x86_64 "$work/existing.o" \
    --static 3 loader i64 --static 0 total i64 --extern labs labs i64,i64
reject "$work/extern-ptr.ccoil" 'raw MIR extern pointer requires memory access' lookup x86_64 "$work/existing.o" \
    --extern offset_cell offset_cell ptr,ptr,i64
reject "$work/extern-ptr.ccoil" 'extern parameter mismatch' lookup x86_64 "$work/existing.o" \
    --allow-memory --extern offset_cell offset_cell ptr,i64,i64
reject "$work/extern-ptr.ccoil" 'extern result mismatch' lookup x86_64 "$work/existing.o" \
    --allow-memory --extern offset_cell offset_cell i64,ptr,i64
reject "$work/extern-integers.ccoil" 'conflicting MIR extern signatures' wrap_int8,wrap_uint8 x86_64 "$work/existing.o" \
    --extern step_int8 same i8,i8 --extern step_uint8 same u8,u8
reject "$work/extern-integers.ccoil" 'extern parameter mismatch' wrap_int16 x86_64 "$work/existing.o" \
    --extern step_int16 step_int16 i16,u16
reject "$work/extern-integers.ccoil" 'extern result mismatch' wrap_uint64 x86_64 "$work/existing.o" \
    --extern step_uint64 step_uint64 i64,u64
reject "$work/extern-void.ccoil" 'extern result mismatch' send_event x86_64 "$work/existing.o" \
    --extern observe observe i64,i64,f64
reject "$work/extern-void.ccoil" 'expected an integer' send_event x86_64 "$work/existing.o" \
    --extern observe observe void,void,f64
reject "$work/extern-bool.ccoil" 'conflicting MIR extern signatures' flag,word x86_64 "$work/existing.o" \
    --extern choose_flag same bool,bool,i64 --extern choose_word same i32,bool,i64
reject "$work/extern-bool.ccoil" 'extern result mismatch' flag x86_64 "$work/existing.o" \
    --extern choose_flag read_byte i32,bool,i64
reject "$work/extern32.ccoil" 'extern parameter mismatch' scale_two x86_64 "$work/existing.o" \
    --extern ldexpf ldexpf f32,f32,i64
reject "$work/extern32.ccoil" 'extern result mismatch' copy_sign x86_64 "$work/existing.o" \
    --extern copysignf copysignf f64,f32,f32
reject "$work/extern32.ccoil" 'extern result mismatch' exponent x86_64 "$work/existing.o" \
    --extern ilogbf ilogbf i64,f32
reject "$work/externs.ccoil" 'unbound MIR extern' weight x86_64 "$work/existing.o" --extern labs labs i64,i64
reject "$work/externs.ccoil" 'extern parameter mismatch' weight x86_64 "$work/existing.o" --extern labs labs i64,f64
reject "$work/externs.ccoil" 'extern result mismatch' weight x86_64 "$work/existing.o" --extern labs labs f64,i64
reject "$work/externs.ccoil" 'duplicate MIR extern' weight x86_64 "$work/existing.o" \
    --extern labs labs i64,i64 --extern labs alternate i64,i64
reject "$deps" 'signature mismatch' twice x86_64 "$work/existing.o" --debug-lines --optimize \
    --import "$leaf" shared_leaf f64,i64
reject "$input" 'missing function' weighted x86_64 "$work/existing.o"
reject "$input" 'repeated function' bump_base,bump_base x86_64 "$work/existing.o"
reject "$input" 'unbound MIR call target' weighted_total x86_64 "$work/existing.o"
reject "$input" 'duplicate MIR entry label' --closure bump_base x86_64 "$work/existing.o" \
    --import "$base" other_base i64
reject "$input" 'signature mismatch' --closure weighted_total x86_64 "$work/existing.o" \
    --import "$pick" weighted_pick i64
reject "$captures" 'missing or incompatible MIR function target' captured,apply_twice x86_64 \
    "$work/existing.o" "${capture_args[@]}"
reject "$two" 'multiple captured targets' --closure two x86_64 "$work/existing.o" \
    --capture-in two invoke_capture i64,i64,i64
reject "$captures" 'no captured target' --closure captured x86_64 "$work/existing.o" \
    --capture-in apply_twice invoke_capture i64,i64,i64
reject "$input" 'missing function' --closure weighted_total x86_64 "$work/existing.o" \
    --import @typo other i64
reject "$work/factory.ccoil" 'cyclic MIR factory wrappers' --closure preset x86_64 "$work/existing.o" \
    --forward-factory preset configured --forward-factory configured preset
reject "$two" 'expected MIR factory heap result' --closure two x86_64 "$work/existing.o" \
    --factory two invoke_two i64,i64,i64
reject "$captures" 'expected MIR factory heap result' --closure captured x86_64 "$work/existing.o" \
    --factory captured invoke_capture i64,i64,i64
head -c 64 "$input" > "$work/broken.ccoil"
reject "$work/broken.ccoil" 'cannot read Coil archive' weighted_total x86_64 "$work/existing.o"
echo "Archive selection, linked execution, and failure handling passed"
