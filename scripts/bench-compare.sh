#!/usr/bin/env bash
# x86-64 Linux only. Compare Armature with Cranelift, GCC and Clang.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
scripts/build-costs.sh
cargo build --quiet --release --locked --manifest-path benchmarks/cranelift/Cargo.toml --target-dir target/cranelift
exec python3 -B benchmarks/compare.py "$@"
