#!/usr/bin/env bash
# Place branches on both sides of each encoding limit. Run the code, then
# check the source lines, call positions and unwind rows around it.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
builds=()
for name in limits metadata; do
    coil package --release --fold-calls off --allow-read --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        "testing/branch_$name.coil" -o "target/branch-$name" &
    builds+=($!)
done
for build in "${builds[@]}"; do wait "$build"; done
python3 -B testing/branch_limits.py
python3 -B testing/branch_metadata.py
