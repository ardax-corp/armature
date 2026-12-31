#!/usr/bin/env bash
# Test-only mixed link. Build the optional archive driver first.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
if [[ $(uname -sm) != "Linux x86_64" ]]; then
    echo "The mixed runtime fixture requires x86-64 Linux" >&2
    exit 1
fi
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
work=$(mktemp -d target/runtime-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
coil compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/products.coil -o "$work/products.ccoil"
coil compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/lanes.coil -o "$work/lanes.ccoil"
for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        scripts/archive-object.sh "$work/products.ccoil" coordinate,ordinate,enabled,element,pick,set_x,set_y,set_active,set_origin_x,point_words,flipped_words,both_scaled,point_sum,active_words,active_or "$arch" \
            "$work/products.o" --coil-unwind product_bail --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-products" || { cat "$work/$mode-products" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/products" tests/products.c "$work/products.o"
        scripts/archive-object.sh "$work/lanes.ccoil" choice_or,choice,sum_pair,weighted,fraction,make_pairs,make_options,append_pair,replace_pair,build_pairs,collect_pairs,maybe_pairs,save_pairs,save_options,build_line,save_line,save_table,refresh_table,matches_choice,update_matches,clear_cell,reset_table,schedule,select_choices,gather_choices,forward_choice,choice_or_none,collect_options,collect_adjusted,adjusted,forward_positive,positive_value "$arch" \
            "$work/lanes.o" --coil-unwind panic --defer queue_cleanup --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-lanes" || { cat "$work/$mode-lanes" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/lanes" tests/lanes.c "$work/lanes.o"
        scripts/archive-object.sh "$work/lanes.ccoil" --closure gather_mixed,matches_mixed "$arch" \
            "$work/mixed-pairs.o" --coil-unwind panic --defer queue_cleanup --mixed-pairs private_ \
            --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-mixed" || { cat "$work/$mode-mixed" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/mixed-pairs" tests/mixed_pairs.c "$work/mixed-pairs.o"
        scripts/archive-object.sh "$work/lanes.ccoil" --closure gather_mixed,matches_mixed "$arch" \
            "$work/plain-mixed.o" --coil-unwind panic --defer queue_cleanup --mixed-pairs private_ \
            --unwind-tables "${flags[@]}" 2>"$work/plain-sites" || { cat "$work/plain-sites" >&2; exit 1; }
        cmp "$work/plain-sites" "$work/$mode-mixed"
        scripts/archive-object.sh "$work/lanes.ccoil" --closure forward_mixed "$arch" \
            "$work/rc-forward.o" --coil-rc --debug-lines "${flags[@]}"
        python3 testing/mixed_lines.py "$work" "$arch"
        scripts/archive-object.sh "$work/lanes.ccoil" --closure add_row,set_row,add_pairs,row_value,clear_entry,fill_entry,change_pair,clear_option "$arch" \
            "$work/rows.o" --coil-unwind panic --defer queue_cleanup --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-rows" || { cat "$work/$mode-rows" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/rows" tests/lane_rows.c "$work/rows.o"
    done
    cmp "$work/normal-mixed" "$work/optimized-mixed"
    cmp "$work/normal-rows" "$work/optimized-rows"
    cmp "$work/normal-lanes" "$work/optimized-lanes"
    cmp "$work/normal-products" "$work/optimized-products"
done
echo "Inline and spilled product fields passed read, write and nested panic checks"
coil compile --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off --auto-par off \
    adapters/fixtures/construct.coil -o "$work/construct.ccoil"
constructors=(sample pair record empty reading saved is_empty reading_value reading_float
              saved_x saved_value optional_x optional_value optional_empty maybe_sample
              result_x result_error outcome status bundle bundle_number bundle_first bundle_last bundle_value bundle_x
              bundle_choose pair_child pair_choose same_event has_payload same_text different_text)
owning=('optional_value$own' 'result_error$own' 'maybe_sample$own' 'outcome$own' 'status$own')
selected=("${constructors[@]}" "${owning[@]}")
for arch in "${targets[@]}"; do
    for mode in normal optimized; do
        flags=()
        if [[ $mode == optimized ]]; then flags+=(--optimize); fi
        scripts/archive-object.sh "$work/construct.ccoil" "$(IFS=,; echo "${selected[*]}")" "$arch" \
            "$work/construct.o" --coil-unwind product_bail --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-construct" || { cat "$work/$mode-construct" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/construct" tests/construct.c "$work/construct.o"
        scripts/archive-object.sh "$work/construct.ccoil" overlap "$arch" "$work/overlap.o" \
            --coil-unwind panic --defer queue_cleanup --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-overlap" || { cat "$work/$mode-overlap" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/overlap" tests/overlap.c "$work/overlap.o"
        scripts/archive-object.sh "$work/construct.ccoil" --closure active_total,sum_heads "$arch" \
            "$work/scan.o" --coil-unwind panic --defer queue_cleanup --unwind-tables --debug-lines "${flags[@]}" \
            2>"$work/$mode-scan" || { cat "$work/$mode-scan" >&2; exit 1; }
        scripts/run-linux-fixture.sh "$arch" "$work/scan" tests/scan.c "$work/scan.o"
    done
    cmp "$work/normal-scan" "$work/optimized-scan"
    cmp "$work/normal-overlap" "$work/optimized-overlap"
    cmp "$work/normal-construct" "$work/optimized-construct"
done
echo "Constructors and matches passed field, ownership, tag and allocation failure checks"

args=(--root adapters/fixtures --root "${COIL_STDLIB:-../coil-stdlib/src}"
      --fold-calls off --auto-par off testing/rc_program.coil)
coil compile "${args[@]}" -o "$work/program.ccoil"
coil package --release --emit obj "${args[@]}" -o "$work/program.o"
names=("${selected[@]/#/construct::}"
       child::child child::value child::maybe_child 'child::maybe_child$own'
       child::success_child 'child::success_child$own' child::error_child 'child::error_child$own'
       forward::picked_value forward::picked_failure forward::picked_success
       'forward::picked_value$own' 'forward::picked_failure$own' 'forward::picked_success$own'
       forward::picked_x forward::failure_x forward::success_x
       forward::picked_empty forward::picked_error forward::choose_option forward::choose_result 'forward::pick_option$own' 'forward::pick_result$own'
       buffers::batch buffers::shifted buffers::shifted_bytes buffers::shifted_flags buffers::shifted_doubles buffers::shifted_singles buffers::prepend_numbers 'buffers::prepend_rows$own' buffers::build_buffers 'buffers::build_rows$own' buffers::choose_batch buffers::select_batch buffers::last_batch 'buffers::workspace$own' buffers::fill_buffers buffers::pack_buffers buffers::encode_words buffers::index_buffers buffers::repeat_buffer buffers::alternate 'buffers::index_buffers$own' 'buffers::repeat_buffer$own' 'buffers::alternate$own' construct::contains_event construct::overlap construct::active_total construct::sum_heads construct::any_positive
       lanes::choice_or lanes::sum_pair lanes::weighted lanes::fraction lanes::make_pairs lanes::make_options lanes::append_pair lanes::replace_pair lanes::build_pairs lanes::collect_pairs lanes::maybe_pairs lanes::save_pairs lanes::save_options lanes::build_line lanes::save_line lanes::save_table lanes::refresh_table lanes::matches_choice lanes::update_matches lanes::clear_cell lanes::reset_table lanes::schedule lanes::select_choices lanes::gather_choices lanes::gather_mixed lanes::matches_mixed lanes::collect_options lanes::collect_adjusted
       lanes::add_row lanes::set_row lanes::add_pairs lanes::row_value lanes::clear_entry lanes::fill_entry lanes::change_pair lanes::clear_option
       retained::choose_text retained::sign_text 'retained::sign_text$own'
       samples::numbers samples::doubles samples::flags samples::octets samples::size samples::fits
       samples::read_int samples::read_float samples::read_bool samples::read_byte
       writes::write_int writes::write_float writes::write_bool writes::write_byte writes::swap 'nested::replace$own' text_rows::write_text elements::read_text elements::read_row
       elements::cell elements::size_row elements::name_at elements::adjacent elements::last_cell elements::across
       elements::head_or elements::pick_column elements::probe_row reduce::total reduce::parity
       reduce::sum_float reduce::product_float reduce::sum_single reduce::product_single
       extrema::max_first_int extrema::min_last_float extrema::max_last_single
       context_slots::advance_counter context_slots::swap_scale context_slots::flip_flag
       products::coordinate products::ordinate products::enabled products::element products::width products::origin products::extend products::add_float products::add_flag products::pick products::fill products::set_x products::set_y products::set_active products::set_origin_x products::set_origin products::append_point products::point_sum products::active_or)
macros=("${constructors[@]^^}" OWN_OPTION OWN_ERROR OWN_MAYBE OWN_OUTCOME OWN_STATUS
        CHILD_REF CHILD_VALUE MAYBE_CHILD MAYBE_CHILD_OWN
        SUCCESS_CHILD SUCCESS_CHILD_OWN ERROR_CHILD ERROR_CHILD_OWN
        PICKED_VALUE PICKED_FAILURE PICKED_SUCCESS
        PICKED_VALUE_OWN PICKED_FAILURE_OWN PICKED_SUCCESS_OWN
        PICKED_X FAILURE_X SUCCESS_X
        PICKED_EMPTY PICKED_ERROR CHOOSE_OPTION CHOOSE_RESULT TAKE_OPTION TAKE_RESULT
        BATCH SHIFTED SHIFTED_BYTES SHIFTED_FLAGS SHIFTED_DOUBLES SHIFTED_SINGLES PREPEND_NUMBERS PREPEND_OWN BUILD_BUFFERS BUILD_ROWS CHOOSE_BATCH SELECT_BATCH LAST_BATCH WORKSPACE FILL_BUFFERS PACK_BUFFERS ENCODE_WORDS INDEX_BUFFERS REPEAT_BUFFER ALTERNATE INDEX_OWN REPEAT_OWN ALTERNATE_OWN CONTAINS_EVENT OVERLAP ACTIVE_TOTAL SUM_HEADS ANY_POSITIVE
        CHOICE_OR SUM_PAIR WEIGHTED FRACTION MAKE_PAIRS MAKE_OPTIONS APPEND_PAIR REPLACE_PAIR BUILD_PAIRS COLLECT_PAIRS MAYBE_PAIRS SAVE_PAIRS SAVE_OPTIONS BUILD_LINE SAVE_LINE SAVE_TABLE REFRESH_TABLE MATCHES_CHOICE UPDATE_MATCHES CLEAR_CELL RESET_TABLE SCHEDULE SELECT_CHOICES GATHER_CHOICES GATHER_MIXED MATCHES_MIXED COLLECT_OPTIONS COLLECT_ADJUSTED
        ADD_ROW SET_ROW ADD_PAIRS ROW_VALUE CLEAR_ENTRY FILL_ENTRY CHANGE_PAIR CLEAR_OPTION
        CHOOSE SIGN OWN NUMBERS DOUBLES FLAGS OCTETS SIZE FITS READ_INT READ_FLOAT READ_BOOL READ_BYTE
        WRITE_INT WRITE_FLOAT WRITE_BOOL WRITE_BYTE SWAP REPLACE WRITE_TEXT READ_TEXT READ_ROW CELL SIZE_ROW NAME_AT ADJACENT LAST_CELL ACROSS
        HEAD_OR PICK_COLUMN PROBE_ROW TOTAL PARITY SUM_FLOAT PRODUCT_FLOAT SUM_SINGLE PRODUCT_SINGLE
        MAX_FIRST_INT MIN_LAST_FLOAT MAX_LAST_SINGLE ADVANCE SWAP_SCALE FLIP_FLAG
        COORDINATE ORDINATE ENABLED ELEMENT WIDTH ORIGIN EXTEND ADD_FLOAT ADD_FLAG PICK FILL SET_X SET_Y SET_ACTIVE SET_ORIGIN_X SET_ORIGIN APPEND_POINT POINT_SUM ACTIVE_OR)
# Only bridge single-word entries. Pair calls stay inside the Armature group,
# independent of the toolkit's private register convention.
group=("${names[@]}" child::pick child::optional 'child::optional$own' child::outcome 'child::outcome$own' forward::pick_option forward::pick_result forward::relay_option forward::relay_result forward::token_empty buffers::buffers 'Vec::new$ptr' 'Vec::with_capacity$scalar' 'Vec::with_capacity$singles' 'Vec::with_capacity$bytes' 'Vec::with_capacity$ptr' lanes::choice lanes::get_item lanes::forward_choice lanes::choice_or_none lanes::forward_positive lanes::positive_value lanes::adjusted lanes::forward_mixed lanes::mixed_choice construct::positive construct::include_row products::point_words products::flipped_words products::both_scaled products::active_words)
slots=(--coil-static 0 i64 --coil-static 1 f64 --coil-static 2 bool)
scripts/archive-object.sh "$work/program.ccoil" "$(IFS=,; echo "${group[*]}")" \
    x86_64 "$work/armature.o" --coil-unwind unexpected_panic --defer unexpected_cleanup --mixed-pairs private_ "${slots[@]}" 2>"$work/normal-sites" || { cat "$work/normal-sites" >&2; exit 1; }
scripts/archive-object.sh "$work/program.ccoil" "$(IFS=,; echo "${group[*]}")" \
    x86_64 "$work/optimized.o" --coil-unwind unexpected_panic --defer unexpected_cleanup --mixed-pairs private_ "${slots[@]}" --optimize --unwind-tables 2>"$work/optimized-sites" || { cat "$work/optimized-sites" >&2; exit 1; }
cmp "$work/normal-sites" "$work/optimized-sites"

# Resolve only the selected private definitions in a disposable object.
# Their indices vary with the compiler and dependencies.
python3 testing/runtime_symbols.py "$work/program.o" "${names[@]}" > "$work/ids"
mapfile -t ids < "$work/ids"
expose=(--globalize-symbol=coil_native_lanes_to_words --globalize-symbol=coil_native_lane_push --globalize-symbol=coil_native_lane_store --globalize-symbol=coil_native_lane_index --globalize-symbol=coil_native_eq --globalize-symbol=coil_native_str_eq --globalize-symbol=coil_native_set_field --globalize-symbol=coil_native_cow_index --globalize-symbol=coil_native_cow_field --globalize-symbol=coil_native_array_push --globalize-symbol=coil_native_view --globalize-symbol=coil_native_rc --globalize-symbol=coil_native_alloc --globalize-symbol=coil_native_len --globalize-symbol=coil_native_index --globalize-symbol=coil_native_store_index --globalize-symbol=coil_native_cow --globalize-symbol=coil_native_host)
weaken=()
defines=()
for i in "${!names[@]}"; do
    expose+=("--globalize-symbol=${ids[i]}")
    weaken+=("--weaken-symbol=${ids[i]}")
    defines+=("-D${macros[i]}=${ids[i]}")
done
objcopy "${expose[@]}" "$work/program.o" "$work/exposed.o"
objcopy "${weaken[@]}" "$work/exposed.o" "$work/runtime.o"
for mode in armature optimized; do
    cc "${defines[@]}" tests/runtime_bridge.S tests/runtime_count.c \
        "$work/runtime.o" "$work/$mode.o" -Wl,--wrap=coil_native_lanes_to_words,--wrap=coil_native_lane_push,--wrap=coil_native_lane_store,--wrap=coil_native_lane_index,--wrap=coil_native_eq,--wrap=coil_native_str_eq,--wrap=coil_native_set_field,--wrap=coil_native_cow_index,--wrap=coil_native_cow_field,--wrap=coil_native_array_push,--wrap=coil_native_view,--wrap=coil_native_rc,--wrap=coil_native_alloc,--wrap=coil_native_len,--wrap=coil_native_index,--wrap=coil_native_store_index,--wrap=coil_native_host,--gc-sections \
        -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o "$work/mixed"
    "$work/mixed" > "$work/$mode.out" 2> "$work/log" || { cat "$work/log" >&2; exit 1; }
    grep -Fxq 'Armature allocations 766 lengths 4547 reads 2242 writes 340 retains 3116 releases 2084 empty 280 zero_retains 360 keeps 34 copies 17 views 102 singles 52 unique 187 pushes 214 replacements 34 detachments 102 structural 204 strings 153 lanes 679 appends 932 stores 119 reserves 341 fills 3 extends 5 conversions 221' "$work/log" || { cat "$work/log" >&2; exit 1; }
done
diff -u "$work/armature.out" "$work/optimized.out"
for engine in native wasm; do
    coil --engine "$engine" "${args[@]}" > "$work/$engine"
    diff -u "$work/$engine" "$work/armature.out"
done
echo "Coil runtime and Armature matched native and Wasm"
cat "$work/log"
# Compare a real panic including its caller frame and process exit status.
check_panic() {
    local label=$1 status=0
    shift
    "$@" >"$work/$label.out" 2>"$work/$label.err" || status=$?
    [[ $status == 1 && ! -s "$work/$label.out" ]] || { cat "$work/$label.err" >&2; exit 1; }
    grep -Fxq "$frame" "$work/$label.err"
}
for fixture in bounds temporary_bounds small_bounds write_bounds nested_bounds text_bounds element_bounds inner_bounds adjacent_bounds probe_bounds reduce_overflow float_bounds owned_bounds owned_write owned_arithmetic owned_power; do
    reason=5
    name=samples::read_int
    site=0
    bridge=tests/runtime_bridge.S
    macro=READ_INT
    options=()
    extra=()
    defines=(-DONLY_PANIC)
    if [[ $fixture == temporary_bounds || $fixture == small_bounds ]]; then
        name=${fixture%_bounds}::lookup_int
        defines+=("-DTEMPORARY=\"$name\"")
    elif [[ $fixture == float_bounds ]]; then
        name=reduce::product_float
        defines+=("-DTEMPORARY=\"$name\"")
    elif [[ $fixture == reduce_overflow ]]; then
        name=reduce::total
        reason=1
        site=1
        defines+=("-DTEMPORARY=\"$name\"")
        extra=(--globalize-symbol=coil_native_rc)
    elif [[ $fixture == probe_bounds ]]; then
        name=elements::probe_row
        site=1
        defines+=("-DTEMPORARY=\"$name\"")
    elif [[ $fixture == adjacent_bounds ]]; then
        name=elements::adjacent
        site=2
        defines+=("-DTEMPORARY=\"$name\"")
    elif [[ $fixture == inner_bounds ]]; then
        name=elements::cell
        site=1
        defines+=("-DTEMPORARY=\"$name\"")
    elif [[ $fixture == element_bounds ]]; then
        name=elements::read_text
        defines+=("-DTEMPORARY=\"$name\"")
        extra=(--globalize-symbol=coil_native_rc)
    elif [[ $fixture == text_bounds ]]; then
        name=text_rows::write_text
        defines+=("-DTEMPORARY=\"$name\"" -DOWNED=1 -DSPILL_SHARE)
        extra=(--globalize-symbol=coil_native_store_index --globalize-symbol=coil_native_host
               --globalize-symbol=coil_native_rc --globalize-symbol=coil_native_defer)
        options=(--defer queue_cleanup)
    elif [[ $fixture == nested_bounds ]]; then
        name='nested::replace$own'
        defines+=("-DTEMPORARY=\"$name\"" -DOWNED=2 -DSPILL_SHARE)
        extra=(--globalize-symbol=coil_native_store_index --globalize-symbol=coil_native_cow
               --globalize-symbol=coil_native_rc --globalize-symbol=coil_native_defer)
        options=(--defer queue_cleanup)
    elif [[ $fixture == write_bounds ]]; then
        name=writes::write_int
        defines+=("-DTEMPORARY=\"$name\"")
        extra=(--globalize-symbol=coil_native_store_index)
    elif [[ $fixture != bounds ]]; then
        name='pick$own'
        site=1
        bridge=tests/runtime_owned.S
        macro=PICK
        options=(--defer queue_cleanup)
        extra=(--globalize-symbol=coil_native_rc --globalize-symbol=coil_native_defer)
        defines=(-DOWNED=4)
        if [[ $fixture == owned_write ]]; then
            name='assign$own'
            defines+=(-DWRITE)
            extra+=(--globalize-symbol=coil_native_store_index)
        elif [[ $fixture == owned_arithmetic ]]; then
            name='ratio$own'
            reason=2
            defines=(-DOWNED=3 -DARITHMETIC)
        elif [[ $fixture == owned_power ]]; then
            name='powered$own'
            reason=3
            defines=(-DOWNED=3 -DPOWER)
        fi
    fi
    args=(--root adapters/fixtures --root "${COIL_STDLIB:-../coil-stdlib/src}"
          --fold-calls off --auto-par off "testing/$fixture.coil")
    coil compile "${args[@]}" -o "$work/bounds.ccoil"
    coil package --release --emit obj "${args[@]}" -o "$work/bounds.o"
    scripts/archive-object.sh "$work/bounds.ccoil" "$name" x86_64 \
        "$work/read.o" --coil-unwind report_panic "${options[@]}" 2>"$work/sites" || { cat "$work/sites" >&2; exit 1; }
    scripts/archive-object.sh "$work/bounds.ccoil" "$name" x86_64 \
        "$work/optimized-read.o" --coil-unwind report_panic "${options[@]}" --optimize --unwind-tables 2>"$work/optimized-sites" || { cat "$work/optimized-sites" >&2; exit 1; }
    cmp "$work/sites" "$work/optimized-sites"
    frame=$(python3 - "$work/sites" "$site" "$fixture" <<'PY'
from pathlib import Path
import sys
index = int(sys.argv[2])
rows = Path(sys.argv[1]).read_text().splitlines()
site, body, value, file_id, start, end, scope = map(int, rows[index].split())
path = Path(f"testing/{sys.argv[3]}.coil" if index else "adapters/fixtures/samples.coil")
if sys.argv[3] in ("temporary_bounds", "small_bounds", "nested_bounds"):
    path = Path("adapters/fixtures") / (sys.argv[3].split("_")[0] + ".coil")
if sys.argv[3] in ("element_bounds", "inner_bounds", "adjacent_bounds", "probe_bounds"):
    path = Path("adapters/fixtures/elements.coil")
if sys.argv[3] in ("reduce_overflow", "float_bounds"):
    path = Path("adapters/fixtures/reduce.coil")
if sys.argv[3] == "text_bounds":
    path = Path("adapters/fixtures/text_rows.coil")
if sys.argv[3] == "write_bounds":
    path = Path("adapters/fixtures/writes.coil")
name, expression = {
    "float_bounds": ("reduce::product_float", b"xs[i]"),
    "reduce_overflow": ("reduce::total", b"acc += xs[i]"),
    "probe_bounds": ("elements::probe_row", b"row[j]"),
    "adjacent_bounds": ("elements::adjacent", b"row[j + 1]"),
    "inner_bounds": ("elements::cell", b"xs[i][j]"),
    "element_bounds": ("elements::read_text", b"xs[i]"),
    "text_bounds": ("text_rows::write_text", b"xs[i] = v"),
    "nested_bounds": ("nested::replace", b"xs[i] = v"),
    "write_bounds": ("writes::write_int", b"xs[i] = v"),
    "small_bounds": ("small::lookup_int", b"xs[i]"),
    "temporary_bounds": ("temporary::lookup_int", b"xs[i]"),
    "bounds": ("samples::read_int", b"xs[i]"),
    "owned_write": ("assign", b"right[i] = true"),
    "owned_bounds": ("pick", b"right[i]"),
    "owned_power": ("powered", b"x ** y"),
    "owned_arithmetic": ("ratio", b"x / y"),
}[sys.argv[3]]
source = path.read_bytes()
assert site == index and body == scope == 0
assert source[start:end].strip() == expression
line = source[:start].count(b"\n") + 1
column = start - source.rfind(b"\n", 0, start) - 1
print(f"  in {name} at {path}:{line}:{column}")
PY
    )
    id=$(python3 testing/runtime_symbols.py "$work/bounds.o" "$name")
    objcopy --globalize-symbol="$id" --globalize-symbol=coil_native_view --globalize-symbol=coil_native_len \
        --globalize-symbol=coil_native_index --globalize-symbol=coil_native_unwind \
        --globalize-symbol=coil_rt_report_texts "${extra[@]}" "$work/bounds.o" "$work/exposed.o"
    objcopy --weaken-symbol="$id" "$work/exposed.o" "$work/runtime.o"
    for mode in mixed optimized; do
        object="$work/read.o"
        if [[ $mode == optimized ]]; then object="$work/optimized-read.o"; fi
        cc "-D$macro=$id" "-DEXPECTED_FRAME=\"$frame\"" "-DEXPECTED_SITE=$site" "-DEXPECTED_REASON=$reason" "${defines[@]}" \
            "$bridge" tests/runtime_unwind.c "$work/runtime.o" "$object" \
            -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o "$work/panic"
        check_panic "$mode" "$work/panic"
    done
    diff -u "$work/mixed.err" "$work/optimized.err"
    for engine in native wasm; do
        check_panic "$engine" coil --engine "$engine" "${args[@]}"
        diff -u "$work/$engine.err" "$work/mixed.err"
    done
    echo "$fixture panic message, source locations, caller trace and exit status matched native and Wasm"
done

scripts/check-self-emit.sh "$@"
