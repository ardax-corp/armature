#!/usr/bin/env bash
# Run after build-library.sh. Native non-Linux runners consume the exported objects.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-varargs.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
for group in varargs managed_varargs; do
    cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface "tests/typed_$group.c" \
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
                python3 -B testing/typed_vararg_lines.py "$arch" "$group" "$obj"
            fi
            case $arch in
                x86_64) ;;
                aarch64|riscv64|riscv64+v) [[ ${1:-} == --cross ]] || continue ;;
                *) continue ;;
            esac
            if [[ $arch == riscv64+v ]]; then
                QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0 \
                    scripts/run-linux-fixture.sh riscv64 "$work/run" "tests/typed_${group%s}_run.c" "$obj"
            else
                scripts/run-linux-fixture.sh "$arch" "$work/run" "tests/typed_${group%s}_run.c" "$obj"
            fi
        done
    done
    echo "$arch typed variadic calls passed"
done
