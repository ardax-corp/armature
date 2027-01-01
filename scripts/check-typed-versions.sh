#!/usr/bin/env bash
# Run after build-library.sh on x86-64 Linux. Object-only, so every target
# runs without a cross toolchain.
set -euo pipefail
cd "$(dirname "$0")/.."
work=$(mktemp -d target/typed-versions.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
cc -std=c11 -O2 -Wall -Wextra -Werror -Itarget -Iinterface tests/typed_versions.c \
    -Ltarget -larmature -Wl,-rpath,'$ORIGIN/..' -o "$work/host"
pids=()
for arch in x86_64 aarch64 riscv64+v; do
    "$work/host" "$arch" >"$work/$arch.log" &
    pids+=($!)
done
for pid in "${pids[@]}"; do wait "$pid"; done
cat "$work"/*.log
echo "Typed input versions and malformed records passed"
