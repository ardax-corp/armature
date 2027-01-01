#!/usr/bin/env bash
# Package the actual driver with both selection modes, then execute it.
set -euo pipefail
cd "$(dirname "$0")/.."
if (( $# > 1 )) || [[ $# == 1 && $1 != --cross ]]; then
    echo "usage: $0 [--cross]" >&2
    exit 2
fi
compiler=${ARMATURE_MIXED_COMPILER:-target/mixed-build/ci-debug/coil}
if [[ ! -x $compiler || ! -x target/armature-emit || ! -x target/archive-build/debug/armature-select ]]; then
    echo "Run scripts/build-archive.sh and scripts/build-mixed.sh --optimized first" >&2
    exit 1
fi
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
export RUST_MIN_STACK=${RUST_MIN_STACK:-16777216}
export COIL_ARMATURE_LEAVES='*' COIL_ARMATURE_AUDIT=1 COIL_ARMATURE_BLOCKS=1
driver=target/mixed-driver
"$compiler" package --no-build-cache --fold-calls off --auto-par off \
    --root src --root interface --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" --allow-read \
    adapters/native.coil -o "$driver" 2>&1 | tee "$driver.log" >&2
# Reject a run silently losing one of the partial bootstrap paths.
for kind in projected continuation 'return tail' 'branch block' 'jump block'; do
    if ! grep -Fq "armature: $kind armature::" "$driver.log"; then
        echo "no Armature driver implementation logged for $kind" >&2
        exit 1
    fi
done
scripts/check-mixed-bootstrap.sh "$driver" "$driver.log" "$@"
