#!/usr/bin/env bash
# Compare a trusted mixed package of adapters/native.coil with the stock driver.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ $# -lt 2 || $# -gt 3 || ! -x $1 || ! -f $2 || ( $# == 3 && $3 != --cross ) ]]; then
    echo "usage: $0 MIXED_DRIVER BUILD_LOG [--cross]" >&2
    exit 2
fi
driver=$(realpath "$1")
grep -E '^armature: selected [1-9][0-9]* of [0-9]+ package bodies$' "$2"
grep -q '^armature: defined armature::' "$2"
awk '
    /^armature: selected / { selected += $3; batches++ }
    /^armature: defined / { installed++ }
    END { if (batches != 1 || selected != installed) exit 1 }
' "$2" || { echo "expected one package with every selected body installed" >&2; exit 1; }
work=$(mktemp -d target/mixed-bootstrap.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
hosts=(x86_64)
if [[ ${3:-} == --cross ]]; then hosts+=(aarch64 riscv64); fi
# Include both successful code generation and the unsupported target diagnostic.
for arch in x86_64 aarch64 riscv64 riscv64+a riscv64+v aarch64-macos x86_64-macos x86_64-windows; do
    for option in --region-runtime --atomic-runtime; do
        if [[ $arch == riscv64+a && $option == --region-runtime ]]; then continue; fi
        reference=0
        actual=0
        target/armature-emit "$arch" "$option" >"$work/reference.o" 2>"$work/reference.err" || reference=$?
        "$driver" "$arch" "$option" >"$work/mixed.o" 2>"$work/mixed.err" || actual=$?
        test "$reference" = "$actual"
        cmp "$work/reference.o" "$work/mixed.o"
        cmp "$work/reference.err" "$work/mixed.err"
        if [[ $option == --atomic-runtime && ( $arch == riscv64 || $arch == riscv64+v ) ]]; then
            test "$actual" = 1
            grep -q 'require riscv64+a' "$work/mixed.err"
        else
            test "$actual" = 0
            test -s "$work/mixed.o"
        fi
    done
    echo "$arch mixed runtime emission matches"
done

if [[ -n ${ARMATURE_DRIVER_ARCHIVE:-} ]]; then
    ln -s "$(realpath "$ARMATURE_DRIVER_ARCHIVE")" "$work/driver.ccoil"
else
    "${COIL:-coil}" compile --root src --root interface --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        --fold-calls off --auto-par off --allow-read adapters/native.coil -o "$work/driver.ccoil"
fi
# Run the same self-compilation twice. The second pass executes only
# objects produced by the mixed driver. Keep the first pass as an oracle.
unset ARMATURE_EMITTER
mkdir "$work/stock" "$work/mixed"
ln -s ../driver.ccoil "$work/stock/driver.ccoil"
ln -s ../driver.ccoil "$work/mixed/driver.ccoil"
scripts/check-self-kernels.sh "$work/stock" "${hosts[@]}"
ARMATURE_EMITTER="$driver" scripts/check-self-kernels.sh "$work/mixed" "${hosts[@]}"
# Compare complete objects too, including relocations, unwind records and
# line tables. Executing a small kernel alone cannot check those sections.
for host in "${hosts[@]}"; do
    for mode in normal optimized; do
        obj="$host-$mode-emitters.o"
        cmp "$work/stock/$obj" "$work/mixed/$obj"
    done
done
echo "mixed bootstrap emitter objects match the stock driver"
for raw in "$work/stock"/*.bin; do cmp "$raw" "$work/mixed/${raw##*/}"; done
echo "mixed bootstrap kernels match the stock driver"
