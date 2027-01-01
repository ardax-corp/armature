#!/usr/bin/env bash
# Build the optional Coil archive selector and the independent Coil emitter.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
if (( $# > 1 )) || [[ $# == 1 && $1 != --cache ]]; then
    echo "usage: $0 [--cache]" >&2
    exit 2
fi
scripts/prepare-archive.sh
cargo build --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build
"${COIL:-coil}" package --release --fold-calls off --allow-read --root src --root interface --root adapters \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/native.coil -o target/armature-emit
if [[ ${1:-} == --cache ]]; then
    "${COIL:-coil}" package --release --fold-calls off --allow-read --allow-write --root src --root interface --root adapters \
        --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/cached.coil -o target/armature-emit-cached
fi
