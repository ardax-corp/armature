#!/usr/bin/env bash
# Build the optional Coil archive selector and the independent Coil emitter.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
scripts/prepare-archive.sh
cargo build --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build
coil package --release --fold-calls off --allow-read --root src --root adapters \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/native.coil -o target/armature-emit
