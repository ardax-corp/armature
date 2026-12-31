#!/usr/bin/env bash
# Build a test compiler without modifying the original Coil checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
source_dir=${COIL_LANG:-../coil-lang}
test -f target/libarmature.so || scripts/build-library.sh
mkdir -p target
work=$(mktemp -d target/mixed-source.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/coil-lang" "$work/adapter"
git -C "$source_dir" archive HEAD | tar -x -C "$work/coil-lang"
git -C "$work/coil-lang" apply --no-index "$PWD/adapters/mixed/coil.patch"
cp adapters/mixed/leaves.rs "$work/coil-lang/coil-native/src/"
cp -R adapters/archive/src "$work/adapter/"
sed 's|path = "coil-lang/|path = "../coil-lang/|g' adapters/archive/Cargo.toml >"$work/adapter/Cargo.toml"
export LIBRARY_PATH="$PWD/target${LIBRARY_PATH:+:$LIBRARY_PATH}"
export CARGO_PROFILE_DEV_DEBUG=0
cargo build --manifest-path "$work/coil-lang/Cargo.toml" --target-dir target/mixed-build --bin coil
