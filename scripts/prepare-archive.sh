#!/usr/bin/env bash
# Prepare the matching host compiler sources for the optional Rust drivers.
set -euo pipefail
cd "$(dirname "$0")/.."
source_dir=${COIL_LANG:-../coil-lang}
if [[ ! -f "$source_dir/compiler/Cargo.toml" ]]; then
    echo "Set COIL_LANG to the Coil checkout matching your compiler" >&2
    exit 1
fi
# The optional driver follows the compiler's dependency versions. Cargo
# trims unrelated workspace packages and adds the local selector package.
mkdir -p target/archive-driver/src
ln -sfnT "$(realpath "$source_dir")" target/archive-driver/coil-lang
cp adapters/archive/Cargo.toml "$source_dir/Cargo.lock" target/archive-driver/
cp adapters/archive/src/*.rs target/archive-driver/src/
mkdir -p target/archive-driver/examples
cp adapters/archive/examples/leaf-batch.rs target/archive-driver/examples/
