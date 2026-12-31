#!/usr/bin/env bash
# Run after build-library.sh. No target libc is required.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-status.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$lib" -Iadapters tests/typed_status.c \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/host"

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        obj="$work/$arch-status-$flags.o"
        "$work/host" "$arch" "$flags" >"$obj"
        case $arch in
            x86_64) ;;
            aarch64|riscv64) [[ ${1:-} == --cross ]] || continue ;;
            *-*)
                if [[ -n ${ARMATURE_TYPED_FIXTURES:-} ]]; then
                    mkdir -p "$ARMATURE_TYPED_FIXTURES"
                    cp "$obj" "$ARMATURE_TYPED_FIXTURES/"
                fi
                continue ;;
            *) continue ;;
        esac
        scripts/run-linux-fixture.sh "$arch" "$work/run" tests/typed_status_run.c "$obj"
    done
    echo "$arch typed guard status passed"
done
