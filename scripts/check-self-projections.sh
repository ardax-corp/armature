#!/usr/bin/env bash
# Run after build-adapter-library.sh with a matching compiler checkout.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/self-projections.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
export LIBRARY_PATH="$PWD/target/adapter${LIBRARY_PATH:+:$LIBRARY_PATH}"
export LD_LIBRARY_PATH="$PWD/target/adapter${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
scripts/prepare-archive.sh
cargo build --manifest-path target/archive-driver/Cargo.toml --target-dir target/archive-build \
    --features leaves --example coverage
archive=${ARMATURE_DRIVER_ARCHIVE:-"$work/driver.ccoil"}
if [[ -z ${ARMATURE_DRIVER_ARCHIVE:-} ]]; then
    "${COIL:-coil}" compile --root src --root interface --root adapters --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        --fold-calls off --auto-par off --allow-read adapters/native.coil -o "$archive"
fi
names=(armature::ir::buffer_result armature::ir::floating armature::ir::is_shift
       armature::ir::is_comparison armature::ir::lanes armature::x64::fits armature::dwarf::lane_index
       armature::simplify::compare)
targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64 riscv64+v); fi
for arch in "${targets[@]}"; do
    target/archive-build/debug/examples/coverage "$archive" "$arch" "${names[@]}" >"$work/tags.S"
    scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" tests/self_tags.c "$work/tags.S"
    echo "$arch recompiled driver enum classifiers passed"
done
