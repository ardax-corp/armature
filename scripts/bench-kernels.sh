#!/usr/bin/env bash
# x86-64 Linux only. Compare Armature with GCC and Clang on kernels of general use.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
scripts/build-costs.sh
exec python3 -B benchmarks/kernel_report.py "$@"
