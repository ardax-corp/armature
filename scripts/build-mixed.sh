#!/usr/bin/env bash
# Build a test compiler without modifying the original Coil checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
source_dir=${COIL_LANG:-../coil-lang}
revision=${COIL_LANG_REF:-HEAD}
mkdir -p target
work=$(mktemp -d target/mixed-source.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/coil-lang" "$work/adapter"
git -C "$source_dir" archive "$revision" | tar -x -C "$work/coil-lang"
if ! git -C "$work/coil-lang" apply --no-index "$PWD/adapters/mixed/coil.patch"; then
    echo "Incompatible Coil sources at $revision. See docs/mixed.md for the tested COIL_LANG_REF." >&2
    exit 1
fi
test -f target/libarmature.so || scripts/build-library.sh
cp adapters/mixed/leaves.rs "$work/coil-lang/coil-native/src/"
cp -R adapters/archive/src adapters/archive/examples "$work/adapter/"
sed 's|path = "coil-lang/|path = "../coil-lang/|g' adapters/archive/Cargo.toml >"$work/adapter/Cargo.toml"
export LIBRARY_PATH="$PWD/target${LIBRARY_PATH:+:$LIBRARY_PATH}"
export CARGO_PROFILE_DEV_DEBUG=0
cargo build --manifest-path "$work/coil-lang/Cargo.toml" --target-dir target/mixed-build --bin coil
