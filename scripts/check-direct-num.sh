#!/usr/bin/env bash
# Run both in-process handoffs against an independent freestanding C reference.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-num.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
src=adapters/fixtures/direct_num.coil
roots=num_add,num_sub,num_mul,num_neg,num_fits,num_chain,num_sqrt,num_bits,num_from_bits,num_round
"${COIL:-coil}" compile --auto-par off --fold-calls off "$src" -o "$work/input.ccoil"

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        options=("$roots" "$arch")
        if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
        "$host" "$work/input.ccoil" "${options[@]}" --typed >"$work/archive.o"
        "$host" --source "$src" "${options[@]}" --typed >"$work/source.o"
        cmp "$work/archive.o" "$work/source.o"
        if [[ $arch == *-* ]]; then
            if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                mkdir -p "$ARMATURE_TYPED_FIXTURES"
                cp "$work/archive.o" "$ARMATURE_TYPED_FIXTURES/$arch-direct_num-$flags.o"
            fi
            continue
        fi
        # None of these intrinsics should require a host math or runtime symbol.
        nm -u "$work/archive.o" >"$work/undefined"
        test ! -s "$work/undefined"
        if [[ $flags == 3 ]]; then
            readelf -wL "$work/archive.o" >"$work/rows"
            for line in 12 17 22 27 32 37 48 53 58 63; do
                grep -Eq "direct_num[.]coil[[:space:]]+$line[[:space:]]" "$work/rows"
            done
        fi
        if [[ ${arch%+v} == "$(uname -m)" || ${1:-} == --cross ]]; then
            "$host" "$work/input.ccoil" "${options[@]}" >"$work/reference.o"
            for obj in "$work/archive.o" "$work/reference.o"; do
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/direct_num.c "$obj"
            done
        fi
    done
    echo "$arch direct numeric intrinsics passed"
done
