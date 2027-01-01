#!/usr/bin/env bash
# Build the optional Rust host against the sibling Linux shared library.
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ ! -f target/adapter/libarmature.so ]]; then
    echo "Run scripts/build-adapter-library.sh first" >&2
    exit 1
fi
scripts/prepare-archive.sh
cargo rustc --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build \
    --features embedded --bin armature-inprocess -- \
    -L "native=$PWD/target/adapter" -C 'link-arg=-Wl,-rpath,$ORIGIN/../../adapter'
