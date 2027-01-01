#!/usr/bin/env bash
# A nonescaping row join may borrow throughout, with no ownership hooks.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/borrow-joins.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
src=adapters/fixtures/direct_owned.coil
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
"${COIL:-coil}" compile --root "$stdlib" --fold-calls off --auto-par off "$src" -o "$work/input.ccoil"
roots=choose_row,mixed_row,measure,pick_double,pick_flag
hooks=(--array-len test_length --array-borrow test_borrow --array-read test_read)

reject() {
    local reason=$1
    shift
    if "$host" "$work/input.ccoil" choose_row x86_64 --borrow-joins "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "accepted invalid borrow options, expected $reason" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -Fq -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject '--borrow-joins requires --typed' --optimize
reject '--borrow-joins requires --optimize' --typed "${hooks[@]}"

# Fallible reads, returned owners and calls between selection and read
# must keep the original transfer and cleanup paths byte for byte.
unchanged() {
    "$host" "$@" --typed --optimize "${hooks[@]}" --retain-return test_retain --release test_release >"$work/owned.o"
    "$host" "$@" --typed --optimize "${hooks[@]}" --retain-return test_retain --release test_release --borrow-joins >"$work/fallback.o"
    cmp "$work/owned.o" "$work/fallback.o"
}
unchanged "$work/input.ccoil" "$roots" x86_64 --try-row-len try_length
unchanged "$work/input.ccoil" "$roots" x86_64 --try-row-read try_read
unchanged --source --root "$stdlib" adapters/fixtures/direct_live.coil live_at,live_join x86_64 --share-row test_share

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    opts=("$roots" "$arch" report --typed --optimize --borrow-joins "${hooks[@]}" --debug-lines --unwind-tables)
    obj="$work/$arch.o"
    "$host" "$work/input.ccoil" "${opts[@]}" >"$obj"
    if [[ $arch == x86_64 ]]; then
        "$host" --source --root "$stdlib" "$src" "${opts[@]}" >"$work/source.o"
        cmp "$work/source.o" "$obj"
    fi
    if [[ $arch == *-* ]]; then
        if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_TYPED_FIXTURES"
            cp "$obj" "$ARMATURE_TYPED_FIXTURES/$arch-direct_borrow_joins.o"
        fi
        continue
    fi
    binary=-
    if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
        binary="$work/run"
        scripts/run-linux-fixture.sh "${arch%+v}" "$binary" tests/direct_borrow_joins.c "$obj"
    fi
    python3 -B testing/direct_index.py "${arch%+v}" "$binary" "$obj" - direct_borrow_joins
done
