#!/usr/bin/env bash
# Exercise the typed ownership contract with opaque tokens and real Coil objects.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-handles.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
src=adapters/fixtures/direct_handles.coil
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
coil=${COIL:-coil}
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
roots='relay_handle,handle_fits,pick_items,pick_items$own,combined_length'
hooks=(--typed --retain-return test_retain --release test_release --array-len test_length)

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    opts=("$roots" "$arch" "${hooks[@]}" --optimize --debug-lines --unwind-tables)
    "$host" "$work/input.ccoil" "${opts[@]}" >"$work/$arch.o"
    if [[ $arch != *-* ]]; then
        python3 - "$arch" "$work/$arch.o" <<'PYTHON'
import subprocess
import sys
from collections import Counter

arch, obj = sys.argv[1:]
def rows(option):
    return [s.split() for s in subprocess.check_output(["readelf", option, obj], text=True).splitlines()]

lines = {int(r[2], 0): int(r[1]) for r in rows("-wL")
         if len(r) >= 3 and r[0].endswith("direct_handles.coil") and r[1].isdigit()}
expected = Counter({("pick_handle", 14): 1, ("handle_length", 24): 1, ("test_length", 19): 1,
                    ("test_length", 48): 2,
                    ("test_retain", 5): 2, ("test_retain", 29): 2, ("test_release", 29): 2})
calls = Counter((r[4], lines[int(r[0], 16) - (arch == "x86_64")]) for r in rows("-Wr")
                if len(r) >= 5 and r[4] in {name for name, line in expected})
assert calls == expected, calls
PYTHON
    fi
    if [[ $arch == x86_64 ]]; then
        "$host" --source --root "$stdlib" "$src" "${opts[@]}" >"$work/source.o"
        cmp "$work/source.o" "$work/$arch.o"
    fi
    if [[ $arch == x86_64 || ( ${1:-} == --cross && $arch != *-* ) ]]; then
        "$host" "$work/input.ccoil" "$roots" "$arch" "${hooks[@]}" >"$work/plain.o"
        for obj in "$work/plain.o" "$work/$arch.o"; do
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/direct_handles.c "$obj"
        done
    fi
    if [[ $arch == *-* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
        mkdir -p "$ARMATURE_TYPED_FIXTURES"
        cp "$work/$arch.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_handles.o"
    fi
done

reject() {
    local reason=$1
    shift
    if "$host" "$@" --typed >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid handle contract, expected $reason" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject 'explicit handle hooks' "$work/input.ccoil" pick_items x86_64
reject 'requires --retain-return' "$work/input.ccoil" pick_items x86_64 --release drop
reject 'requires --release' "$work/input.ccoil" 'pick_items$own' x86_64 --retain-return keep
reject 'requires --array-len' "$work/input.ccoil" handle_fits x86_64 --release drop
reject 'conflicting import' "$work/input.ccoil" pick_items x86_64 --retain-return same --release same
reject 'conflicts with import' "$work/input.ccoil" pick_items x86_64 --retain-return pick_items
"$coil" compile --memory none "${args[@]}" -o "$work/none.ccoil"
reject 'reference-counted Coil MIR' "$work/none.ccoil" pick_items x86_64 --retain-return keep

# Redirect private entries in a disposable object. Only this test shim
# knows the toolkit's private context register.
mixed_link() {
    "$coil" package --release --emit obj "${args[@]}" -o "$work/program.o"
    python3 testing/runtime_symbols.py "$work/program.o" "${names[@]}" >"$work/ids"
    mapfile -t ids <"$work/ids"
    expose=(--globalize-symbol=coil_native_rc --globalize-symbol=coil_native_len --globalize-symbol=coil_native_alloc --globalize-symbol=coil_native_index
            --globalize-symbol=coil_native_store_index --globalize-symbol=coil_native_cow --globalize-symbol=coil_native_host)
    weaken=()
    defines=("$@")
    for i in "${!ids[@]}"; do
        expose+=("--globalize-symbol=${ids[i]}")
        weaken+=("--weaken-symbol=${ids[i]}")
        defines+=("-D${macros[i]}=${ids[i]}")
    done
    objcopy "${expose[@]}" "$work/program.o" "$work/exposed.o"
    objcopy "${weaken[@]}" "$work/exposed.o" "$work/runtime.o"
    cc "${defines[@]}" tests/direct_handles_bridge.S tests/direct_handles_runtime.c \
        "$work/runtime.o" "$work/x86_64.o" -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -o "$work/mixed"
    "$work/mixed" >"$work/output" 2>"$work/counts"
    grep -Fxq "$counts" "$work/counts" || { cat "$work/counts" >&2; exit 1; }
    for engine in native wasm; do
        "$coil" --engine "$engine" "${args[@]}" >"$work/$engine"
        diff -u "$work/$engine" "$work/output"
    done
    echo "$src matched native and Wasm"
}
names=(relay_handle pick_handle handle_length handle_fits 'pick_items$own' combined_length)
macros=(RELAY PICK LENGTH FITS TAKE COMBINED)
counts='retains 6 releases 3 lengths 15'
mixed_link

src=adapters/fixtures/direct_arrays.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
names=(int_array double_array bool_array byte_array choose_array empty_array single_array)
roots=$(IFS=,; echo "${names[*]}")
hooks=(--typed --array-new test_array --allow-memory)
reject 'requires --allow-memory' "$work/input.ccoil" int_array x86_64 --array-new test_array
reject 'requires --array-new' "$work/input.ccoil" int_array x86_64 --retain-return test_retain
check_operators() {
    local fixture=$1 arch obj
    shift
    for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
        opts=("$roots" "$arch" report "${hooks[@]}" --optimize --debug-lines --unwind-tables)
        "$host" "$work/input.ccoil" "${opts[@]}" >"$work/checked.o"
        if [[ $arch == x86_64 ]]; then
            "$host" --source --root "$stdlib" "$src" "${opts[@]}" >"$work/source.o"
            cmp "$work/source.o" "$work/checked.o"
        fi
        if [[ $arch == x86_64 || ( ${1:-} == --cross && $arch != *-* ) ]]; then
            "$host" "$work/input.ccoil" "$roots" "$arch" "${hooks[@]}" >"$work/$arch.o"
            for obj in "$work/$arch.o" "$work/checked.o"; do
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "tests/$fixture.c" "$obj"
            done
            case $fixture in
                direct_arrays)
                    python3 -B testing/direct_arrays.py "${arch%+v}" "$work/run" "$work/checked.o"
                    ;;
                direct_reads|direct_writes|direct_elements)
                    scripts/archive-object.sh "$work/input.ccoil" "$roots" "$arch" "$work/ref.o" report --coil-rc --optimize --unwind-tables
                    scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "tests/$fixture.c" "$work/ref.o" -DARCHIVE
                    python3 -B testing/direct_index.py "${arch%+v}" "$work/run" "$work/checked.o" "$work/ref.o" "$fixture"
                    ;;
                *)
                    python3 -B testing/direct_index.py "${arch%+v}" "$work/run" "$work/checked.o" - "$fixture"
                    ;;
            esac
        elif [[ $arch == *-* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            cp "$work/checked.o" "$ARMATURE_TYPED_FIXTURES/$arch-$fixture.o"
        fi
    done
}
check_operators direct_arrays "${1:-}"
macros=(INTS DOUBLES FLAGS BYTES CHOOSE EMPTY SINGLES)
counts='allocations 21 retains 21 releases 0 lengths 0'
mixed_link -DARRAYS

src=adapters/fixtures/samples.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
names=(read_int read_float read_bool read_byte read_pair)
roots=$(IFS=,; echo "${names[*]}")
hooks=(--typed --array-len test_length --array-read test_read)
reject 'requires --array-len' "$work/input.ccoil" read_int x86_64 --array-read test_read
reject 'requires --array-read' "$work/input.ccoil" read_int x86_64 --array-len test_length
check_operators direct_reads "${1:-}"
macros=(READ_INT READ_FLOAT READ_BOOL READ_BYTE READ_PAIR)
counts='reads 6 retains 0 releases 0 lengths 6'
mixed_link -DREADS

src=adapters/fixtures/writes.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
names=(write_int write_float write_bool write_byte swap)
roots=$(IFS=,; echo "${names[*]}")
hooks=(--typed --array-len test_length --array-read test_read --array-write test_write)
reject 'requires --array-write' "$work/input.ccoil" write_int x86_64 --array-len test_length
reject 'requires --array-len' "$work/input.ccoil" write_int x86_64 --array-write test_write
check_operators direct_writes "${1:-}"
macros=(WRITE_INT WRITE_FLOAT WRITE_BOOL WRITE_BYTE SWAP)
counts='writes 6 reads 2 retains 0 releases 0 lengths 8'
mixed_link -DWRITES

src=adapters/fixtures/elements.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
names=(read_text read_row cell size_row deep name_at adjacent last_cell across head_or pick_column probe_row)
roots=$(IFS=,; echo "${names[*]}")
hooks=(--typed --array-len test_length --array-borrow test_borrow --array-read test_read --retain-return test_retain)
reject 'requires --array-borrow' "$work/input.ccoil" read_row x86_64 --array-len test_length --array-read test_read
reject 'requires --retain-return' "$work/input.ccoil" read_text x86_64 --array-len test_length --array-borrow test_borrow
check_operators direct_elements "${1:-}"
macros=(EL_READ_TEXT EL_READ_ROW EL_CELL EL_SIZE_ROW EL_DEEP EL_NAME_AT EL_ADJACENT EL_LAST_CELL EL_ACROSS EL_HEAD_OR EL_PICK_COLUMN EL_PROBE_ROW)
counts='borrows 15 reads 12 retains 3 releases 0 lengths 30'
mixed_link -DELEMENTS

src=adapters/fixtures/direct_owned.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
names=(choose_row mixed_row measure pick_double pick_flag)
roots=$(IFS=,; echo "${names[*]}")
hooks=(--typed --array-len test_length --array-borrow test_borrow --array-read test_read
       --retain-return test_retain --release test_release)
reject 'requires --release' "$work/input.ccoil" choose_row x86_64 --array-len size --array-borrow child --retain-return keep
reject 'requires --retain-return' "$work/input.ccoil" mixed_row x86_64 --array-len size --array-borrow child --release drop
reject 'requires --array-read' "$work/input.ccoil" measure x86_64 --array-len size --array-borrow child --retain-return keep --release drop
check_operators direct_owned "${1:-}"
macros=(OWN_CHOOSE OWN_MIXED OWN_MEASURE OWN_DOUBLE OWN_FLAG)
counts='borrows 7 reads 4 retains 8 releases 8 lengths 15'
mixed_link -DOWNED -DELEMENTS

src=adapters/fixtures/nested.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
roots='replace,replace$own'
base=(--array-len test_length --release test_release --array-replace test_replace)
hooks=(--typed "${base[@]}" --share-row test_share)
reject 'requires --share-row' "$work/input.ccoil" replace x86_64 "${base[@]}"
reject 'requires --array-replace' "$work/input.ccoil" replace x86_64 --array-len size --share-row share
check_operators direct_replace "${1:-}"
names=('replace$own')
macros=(TAKE_ROW)
counts='stores 1 retains 1 releases 3 lengths 1'
mixed_link -DREPLACE_ROW

src=adapters/fixtures/text_rows.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
roots=write_text
hooks=(--typed "${base[@]}" --retain-return test_retain --keep-text test_keep)
reject 'requires --keep-text' "$work/input.ccoil" write_text x86_64 "${base[@]}" --retain-return retain
reject 'requires --retain-return' "$work/input.ccoil" write_text x86_64 "${base[@]}" --keep-text compact
reject "requires --retain-return" "$work/input.ccoil" write_text x86_64 "${base[@]}" --try-keep-text compact
reject "cannot be combined" "$work/input.ccoil" write_text x86_64 "${base[@]}" --retain-return retain --keep-text keep --try-keep-text compact
check_operators direct_keep "${1:-}"
names=(write_text)
macros=(PUT_TEXT)
counts='stores 1 retains 1 releases 1 lengths 1'
mixed_link -DKEEP_TEXT

src=adapters/fixtures/direct_returned.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
"$coil" compile "${args[@]}" -o "$work/input.ccoil"
names=(returned_size returned_at returned_first)
roots=$(IFS=,; echo "${names[*]}")
base=(--array-len test_length --array-borrow test_borrow --retain-return test_retain)
hooks=(--typed "${base[@]}" --array-read test_read --share-row test_share --release test_release)
reject 'requires --share-row' "$work/input.ccoil" returned_size x86_64 "${base[@]}" --release drop
reject 'requires --release' "$work/input.ccoil" returned_size x86_64 "${base[@]}" --share-row share
reject 'requires --array-read' "$work/input.ccoil" returned_at x86_64 "${base[@]}" --share-row share --release drop
check_operators direct_returned "${1:-}"
macros=(RETURNED_SIZE RETURNED_AT RETURNED_FIRST)
counts='borrows 4 reads 3 retains 8 releases 8 lengths 8'
mixed_link -DRETURNED -DELEMENTS

# Keep the owner live across one or two calls with the actual Coil heap.
src=adapters/fixtures/direct_live.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
names=(live_at live_twice live_join)
roots=$(IFS=,; echo "${names[*]}")
"$host" --source --root "$stdlib" "$src" "$roots" x86_64 "${hooks[@]}" \
    --optimize --unwind-tables --debug-lines >"$work/x86_64.o"
macros=(LIVE_AT LIVE_TWICE LIVE_JOIN)
counts='borrows 3 reads 3 retains 5 releases 5 lengths 6'
mixed_link -DLIVE -DRETURNED -DELEMENTS

# Run each checked helper with the real runtime's row-sharing hooks.
src=adapters/fixtures/direct_guards.coil
args=(--root "$stdlib" --fold-calls off --auto-par off "$src")
names=(guard_add guard_sub guard_div guard_rem guard_left guard_right guard_mul guard_sum_mul guard_div_rem guard_rem_add guard_shifts guard_early guard_nested guard_pipeline guard_route guard_predicate guard_pow guard_pow_add)
roots=$(IFS=,; echo "${names[*]}")
"$host" --source --root "$stdlib" "$src" "$roots" x86_64 "${hooks[@]}" \
    --optimize --unwind-tables --debug-lines >"$work/x86_64.o"
macros=(GUARD_ADD GUARD_SUB GUARD_DIV GUARD_REM GUARD_LEFT GUARD_RIGHT GUARD_MUL GUARD_SUM_MUL GUARD_DIV_REM GUARD_REM_ADD GUARD_SHIFTS GUARD_EARLY GUARD_NESTED GUARD_PIPELINE GUARD_ROUTE GUARD_PREDICATE GUARD_POW GUARD_POW_ADD)
counts='borrows 18 reads 18 retains 36 releases 36 lengths 36'
mixed_link -DGUARDS -DRETURNED -DELEMENTS
