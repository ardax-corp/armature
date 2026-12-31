#!/usr/bin/env bash
# Check two-result Coil MIR, including a high result live through a select.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-pairs.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
cross=${1:-}

check() {
    local group=$1 src=$2 roots=$3 oracle=$4
    local archive="$work/$group.ccoil" arch flags
    "${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off "$src" -o "$archive"
    for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
        for flags in 0 3; do
            local options=("$roots" "$arch" --typed)
            if [[ $flags == 3 ]]; then options+=(--optimize --unwind-tables --debug-lines); fi
            "$host" "$archive" "${options[@]}" >"$work/out.o"
            "$host" --source --root "$stdlib" "$src" "${options[@]}" >"$work/source.o"
            cmp "$work/out.o" "$work/source.o"
            if [[ $arch == *-* ]]; then
                if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    mkdir -p "$ARMATURE_TYPED_FIXTURES"
                    cp "$work/out.o" "$ARMATURE_TYPED_FIXTURES/$arch-$group-$flags.o"
                fi
                continue
            fi
            if [[ $flags == 3 ]]; then
                local reference=()
                if [[ $group == direct_pairs ]]; then
                    "$host" "$archive" "$roots" "$arch" --optimize --unwind-tables --debug-lines >"$work/reference.o"
                    reference=("$work/reference.o")
                fi
                python3 -B testing/direct_pairs.py "$arch" "$group" "$work/out.o" "${reference[@]}"
            fi
            if [[ $arch == x86_64 || $cross == --cross ]]; then
                scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "$oracle" "$work/out.o"
            fi
        done
        echo "$arch $group typed pair results passed"
    done
}

roots=choice,chosen,reading,read_or,values,combine_pair,doubles,difference,reversed
roots+=,integers,distance,swap_flags,check_flags,maybe_flag,flag_or,mark_word,flagged_number,number_flag
check direct_pairs adapters/fixtures/pairs.coil "$roots" tests/pairs.c
check direct_select adapters/fixtures/direct_pairs.coil typed_pair_select tests/typed_direct_pairs.c
