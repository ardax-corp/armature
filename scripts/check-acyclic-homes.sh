#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p target
work=$(mktemp -d target/acyclic-homes.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
arches=("$(uname -m)")
if [[ ${1:-} == --cross ]]; then arches=(x86_64 aarch64 riscv64); fi
for arch in "${arches[@]}"; do
    "${COIL:-coil}" --engine wasm --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        --fold-calls off testing/acyclic_homes.coil -- "$arch" >"$work/$arch.o"
    scripts/run-linux-fixture.sh "$arch" "$work/run" tests/acyclic_homes.c "$work/$arch.o"
    echo "$arch acyclic GP spill reclamation passed"
done
