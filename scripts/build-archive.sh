#!/usr/bin/env bash
# Build the optional Coil archive selector and the independent Coil emitter.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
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
cp adapters/archive/src/main.rs target/archive-driver/src/
cargo build --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build
coil package --release --fold-calls off --allow-read --root src --root adapters \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" adapters/native.coil -o target/armature-emit
