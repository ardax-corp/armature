#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
coil package --release --fold-calls off --allow-read --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" testing/encode.coil -o target/test-encode
python3 -B testing/encodings_check.py
python3 -B testing/rv64_check.py
python3 -B testing/conditional_check.py
python3 -B testing/offset_check.py
python3 -B testing/integer_check.py
python3 -B testing/limbs_check.py
python3 -B testing/floating_check.py
