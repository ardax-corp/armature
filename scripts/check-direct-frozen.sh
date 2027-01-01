#!/usr/bin/env bash
# Compile Coil's actual math::atan dependency and scalar snapshot reads.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/direct-frozen.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
host=target/archive-build/debug/armature-inprocess
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
src=adapters/fixtures/frozen.coil
roots=frozen_bias,frozen_scale,frozen_enabled,frozen_atan
"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off "$src" -o "$work/read.ccoil"
"${COIL:-coil}" compile --root "$stdlib" --auto-par off --fold-calls off --allow-libc \
    adapters/fixtures/statics.coil -o "$work/write.ccoil"

reject() {
    local reason=$1
    shift
    if "$host" "$@" >"$work/bad.o" 2>"$work/error"; then
        echo "unexpected success with $*" >&2
        exit 1
    fi
    test ! -s "$work/bad.o"
    grep -q -- "$reason" "$work/error" || { cat "$work/error" >&2; exit 1; }
}
reject 'requires --typed' "$work/read.ccoil" "$roots" x86_64 --freeze-statics
reject 'compiled .ccoil archive' --source "$src" "$roots" x86_64 --typed --freeze-statics
reject 'LoadStatic' "$work/read.ccoil" frozen_scale x86_64 --typed
# magnitude only reads counter, but unselected functions write it.
reject 'mutable static slot' "$work/write.ccoil" magnitude x86_64 --typed --freeze-statics
reject 'write to static slot' "$work/write.ccoil" reset_to x86_64 --typed --freeze-statics

for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    for mode in plain optimized; do
        opts=(--typed --freeze-statics)
        if [[ $mode == optimized ]]; then opts+=(--optimize --debug-lines --unwind-tables --jobs 2); fi
        "$host" "$work/read.ccoil" "$roots" "$arch" "${opts[@]}" >"$work/out.o"
        test -s "$work/out.o"
        if [[ $arch == *-* ]]; then continue; fi
        nm -u "$work/out.o" >"$work/undefined"
        test ! -s "$work/undefined"
        if [[ $mode == optimized ]]; then
            readelf -wL "$work/out.o" >"$work/lines"
            for line in 12 17 22 27; do
                grep -Eq "frozen[.]coil[[:space:]]+$line[[:space:]]" "$work/lines"
            done
        fi
        if [[ $arch == x86_64 || ${1:-} == --cross ]]; then
            scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/frozen.c "$work/out.o"
        fi
    done
    echo "$arch typed scalar snapshots passed"
done
