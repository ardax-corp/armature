#!/usr/bin/env bash
# Check the direct typed scalar memory producer against actual Coil MIR.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-memory.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/raw.coil
roots=exchange8,exchange16,exchange32,exchange64,read_after_write
archive="$work/raw.ccoil"
"${COIL:-coil}" compile --allow-memory --root "$stdlib" --auto-par off --fold-calls off "$src" -o "$archive"

reject() {
    local expected=$1
    shift
    if "$host" "$@" >"$work/rejected.o" 2>"$work/err"; then
        echo "accepted invalid memory request: $*" >&2
        exit 1
    fi
    test ! -s "$work/rejected.o"
    grep -Fq -- "$expected" "$work/err" || { cat "$work/err" >&2; exit 1; }
}
reject --allow-memory --source --root "$stdlib" "$src" exchange8 x86_64 --typed
reject --allow-memory "$archive" exchange8 x86_64 --typed
reject --allow-memory "$archive" read_after_write x86_64 --typed
reject 'native_id: 280' "$archive" move_range x86_64 --typed --allow-memory
reject 'native_id: 278' --source --root "$stdlib" adapters/fixtures/atomic.coil compare_word x86_64 --typed --allow-memory

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=("$roots" "$arch" --typed --allow-memory)
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$archive" "${options[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_memory-$flags.o"
            fi
        elif [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_memory.c "$work/out.o"
        fi
    done
    echo "$arch typed scalar memory passed"
done
