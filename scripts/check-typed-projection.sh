#!/usr/bin/env bash
# Run after build-library.sh. Cross-target consumers need no target libc.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-projection.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$lib" -Iinterface tests/typed_projection.c \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/host"

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    action=compiled
    for flags in 0 3; do
        obj="$work/$arch-projection-$flags.o"
        "$work/host" "$arch" "$flags" >"$obj"
        case $arch in
            x86_64) ;;
            aarch64|riscv64|riscv64+v) [[ ${1:-} == --cross ]] || continue ;;
            *-*)
                if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    mkdir -p "$ARMATURE_TYPED_FIXTURES"
                    cp "$obj" "$ARMATURE_TYPED_FIXTURES/"
                fi
                continue ;;
            *) continue ;;
        esac
        runner=()
        if [[ $arch == riscv64+v ]]; then
            runner=(env QEMU_CPU=rv64,v=true,vlen=128,vext_spec=v1.0)
        fi
        "${runner[@]}" scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" \
            -DARM_PROJECTION_RUN tests/typed_projection.c "$obj"
        action=executed
    done
    echo "$arch typed local projections $action"
done
