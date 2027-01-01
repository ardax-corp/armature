#!/usr/bin/env bash
# Run after build-library.sh. Native non-Linux runners consume the exported objects.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-varargs.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
for group in varargs managed_varargs; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iadapters "tests/typed_$group.c" \
        -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/$group"
done

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for group in varargs managed_varargs; do
        for flags in 0 3; do
            obj="$work/$arch-$group-$flags.o"
            "$work/$group" "$arch" "$flags" >"$obj"
            test -s "$obj"
            if [[ $flags == 3 ]]; then
                "$work/$group" "$arch" "$flags" 2 >"$work/workers.o"
                cmp "$obj" "$work/workers.o"
            fi
            if [[ $arch == *-* ]]; then
                if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    mkdir -p "$ARMATURE_TYPED_FIXTURES"
                    cp "$obj" "$ARMATURE_TYPED_FIXTURES/"
                fi
                continue
            fi
            if [[ $flags == 3 ]]; then
                readelf --debug-dump=decodedline "$obj" >"$work/lines"
                for line in 11 21 31; do
                    grep -Eq "$group[.]coil[[:space:]]+$line[[:space:]]" "$work/lines"
                done
            fi
            case $arch in
                x86_64) ;;
                aarch64|riscv64) [[ ${1:-} == --cross ]] || continue ;;
                *) continue ;;
            esac
            scripts/run-linux-fixture.sh "$arch" "$work/run" "tests/typed_${group%s}_run.c" "$obj"
        done
    done
    echo "$arch typed variadic calls passed"
done
