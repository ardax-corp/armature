#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
coil package --release --fold-calls off --allow-read --root src --root testing \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/compile.coil -o target/test-compile
python3 -B testing/differential.py "$@"
