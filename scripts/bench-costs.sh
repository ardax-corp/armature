#!/usr/bin/env bash
# Linux only. Compare compile cost and generated code with each pass on and off.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
scripts/build-costs.sh
exec python3 -B benchmarks/costs.py "$@"
