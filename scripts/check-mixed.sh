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
defined=(leaf_bits leaf_blend leaf_pick leaf_invert leaf_different leaf_stack)
fallback=(needs_check needs_bool_check)
for mode in automatic mixed baseline; do
    unset COIL_ARMATURE_LEAVES
    if [[ $mode == automatic ]]; then
        export COIL_ARMATURE_LEAVES='*'
    elif [[ $mode == mixed ]]; then
        COIL_ARMATURE_LEAVES=$(IFS=,; echo "${defined[*]},${fallback[*]},absent_function")
        export COIL_ARMATURE_LEAVES
    fi
    "$compiler" "${options[@]}" -o "$work/$mode" 2>"$work/$mode.log" || {
        cat "$work/$mode.log" >&2
        exit 1
    }
    cat "$work/$mode.log" >&2
    "${runner[@]}" "$work/$mode" >"$work/$mode.out"
done
if grep -q '^armature: defined ' "$work/baseline.log"; then exit 1; fi
grep -q '^armature: no compiled body named absent_function$' "$work/mixed.log"
grep -Eq '^armature: selected [1-9][0-9]* of [1-9][0-9]* package bodies$' "$work/automatic.log"
for name in "${defined[@]}"; do
    grep -q "^armature: defined $name " "$work/automatic.log"
    grep -q "^armature: defined $name " "$work/mixed.log"
done
for name in "${fallback[@]}"; do
    if grep -q "^armature: defined $name " "$work/automatic.log"; then exit 1; fi
    grep -q "^armature: fallback $name " "$work/mixed.log"
done
printf '%s\n' 251 4.5 true false 107 251 245 255 -256 >"$work/expected.out"
cmp "$work/expected.out" "$work/baseline.out"
cmp "$work/baseline.out" "$work/mixed.out"
cmp "$work/baseline.out" "$work/automatic.out"
echo "mixed Coil package passed"
