#!/usr/bin/env bash
# Exercise direct Coil MIR with and without switch recognition.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-switch.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/direct_switch.coil
roots=typed_sparse,typed_if_chain,typed_join
archive="$work/switch.ccoil"
"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off "$src" -o "$archive"

reject() {
    local expected=$1
    shift
    if "$host" "$archive" "$roots" x86_64 --balance-switches "$@" >"$work/rejected.o" 2>"$work/err"; then
        echo "accepted --balance-switches without $expected" >&2
        exit 1
    fi
    test ! -s "$work/rejected.o"
    grep -Fq -- "--balance-switches requires $expected" "$work/err"
}
reject --typed --optimize
reject --optimize --typed

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=("$roots" "$arch")
        direct=(--typed)
        if [[ $flags == 3 ]]; then
            options+=(--optimize --unwind-tables --debug-lines)
            direct+=(--balance-switches)
        fi
        "$host" "$archive" "${options[@]}" "${direct[@]}" >"$work/out.o"
        "$host" --source --root "$stdlib" "$src" "${options[@]}" "${direct[@]}" >"$work/source.o"
        cmp "$work/out.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_switch-$flags.o"
            fi
            continue
        fi
        if [[ $flags == 3 ]]; then
            # Checked arithmetic and a direct call in separate arms retain
            # their original source positions, as does the checked join.
            readelf -wL "$work/out.o" >"$work/decoded"
            for line in 75 78 82; do
                grep -Eq "direct_switch[.]coil[[:space:]]+$line[[:space:]]" "$work/decoded"
            done
        fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            "$host" "$archive" "${options[@]}" >"$work/reference.o"
            objects=("$work/out.o" "$work/reference.o")
            if [[ $flags == 3 ]]; then
                "$host" "$archive" "${options[@]}" --typed >"$work/plain.o"
                if cmp -s "$work/plain.o" "$work/out.o"; then
                    echo "switch optimization did not change the fixture" >&2
                    exit 1
                fi
                objects+=("$work/plain.o")
            fi
            for obj in "${objects[@]}"; do
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_direct_switch.c "$obj"
            done
        fi
    done
    echo "$arch direct switches passed"
done
