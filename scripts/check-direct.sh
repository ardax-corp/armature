#!/usr/bin/env bash
# Compare Coil's captured and archived MIR through the public typed interface.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
src=adapters/fixtures/direct.coil
roots=typed_accumulate,typed_compare,typed_scale,typed_different
"${COIL:-coil}" compile --auto-par off --fold-calls off "$src" -o "$work/direct.ccoil"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=()
        if [[ $flags == 3 ]]; then options=(--optimize --unwind-tables --debug-lines); fi
        obj="$work/$arch-$flags.o"
        "$host" "$work/direct.ccoil" "$roots" "$arch" --typed "${options[@]}" >"$obj"
        if [[ $flags == 3 ]]; then
            "$host" --source "$src" "$roots" "$arch" --typed "${options[@]}" >"$work/source.o"
            cmp "$obj" "$work/source.o"
            if [[ $arch != *-* ]]; then
                readelf -wL "$obj" >"$work/decoded"
                grep -Eq 'direct[.]coil[[:space:]]+12[[:space:]]' "$work/decoded"
            fi
        fi
        if [[ $arch == *-* && -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
            mkdir -p "$ARMATURE_TYPED_FIXTURES"
            cp "$obj" "$ARMATURE_TYPED_FIXTURES/$arch-direct-$flags.o"
        fi
        if [[ $arch == x86_64 || ( ${1:-} == --cross && $arch != *-* ) ]]; then
            # Run both handoffs against the same independent rounding checks.
            "$host" "$work/direct.ccoil" "$roots" "$arch" "${options[@]}" >"$work/reference.o"
            for input in "$obj" "$work/reference.o"; do
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_run.c "$input"
            done
        fi
    done
    echo "$arch direct typed handoff passed"
done
if "$host" "$work/direct.ccoil" typed_checked_add x86_64 --typed >"$work/bad.o" 2>"$work/error"; then
    echo "expected rejection of unchecked lowering" >&2
    exit 1
fi
test ! -s "$work/bad.o"
grep -q 'typed_checked_add: unsupported I64 Add' "$work/error"
