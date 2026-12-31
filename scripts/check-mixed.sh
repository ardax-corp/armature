#!/usr/bin/env bash
# Verify dispatch as well as behavior. A fallback-only build must fail.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/mixed-test.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LD_LIBRARY_PATH="$PWD/target${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-8388608}
compiler=target/mixed-build/debug/coil
options=(package --no-build-cache --strip-debug --fold-calls off --auto-par off
         --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/fixtures/mixed.coil)
runner=()
case ${1:-} in
    "") ;;
    --aarch64)
        export CC=${CC:-aarch64-linux-gnu-gcc}
        options+=(--target aarch64-unknown-linux-gnu)
        runner=(qemu-aarch64)
        ;;
    *) echo "usage: $0 [--aarch64]" >&2; exit 2 ;;
esac
for mode in mixed baseline; do
    unset COIL_ARMATURE_LEAVES
    if [[ $mode == mixed ]]; then
        export COIL_ARMATURE_LEAVES=leaf_bits,leaf_blend,needs_check
    fi
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$work/$mode.log" || {
        cat "$work/$mode.log" >&2
        exit 1
    }
    cat "$work/$mode.log" >&2
    "${runner[@]}" "$work/$mode" >"$work/$mode.out"
done
if grep -q '^armature: defined ' "$work/baseline.log"; then exit 1; fi
grep -q '^armature: defined leaf_bits ' "$work/mixed.log"
grep -q '^armature: defined leaf_blend ' "$work/mixed.log"
grep -q '^armature: fallback needs_check ' "$work/mixed.log"
cmp "$work/baseline.out" "$work/mixed.out"
grep -qx '251' "$work/mixed.out"
grep -qx '4.5' "$work/mixed.out"
echo "mixed Coil package passed"
