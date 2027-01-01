#!/usr/bin/env bash
# Run after build-library.sh. No target libc is required.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-tables.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
lib=${ARMATURE_LIBRARY_DIR:-target}
cc -std=c11 -O2 -Wall -Wextra -Werror -I"$lib" -Iinterface tests/typed_tables.c \
    -L"$lib" -larmature -Wl,-rpath,"$(realpath "$lib")" -o "$work/host"

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for flags in 0 3; do
        obj="$work/$arch-tables-$flags.o"
        "$work/host" "$arch" "$flags" >"$obj"
        if [[ $arch == *-* ]]; then continue; fi
        nm "$obj" >"$work/symbols"
        for name in lookup_bits scale_bits; do
            grep -Eq " R $name$" "$work/symbols"
        done
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/typed_tables_run.c "$obj"
        fi
    done
    echo "$arch typed read-only tables passed"
done
