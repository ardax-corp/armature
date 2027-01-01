#!/usr/bin/env bash
# Link ELF, Mach-O and COFF objects at their relocation limits, then compare
# RV64 instructions with the features each object declares.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
builds=()
for name in object-limits rv64-features; do
    coil package --release --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
        "testing/${name//-/_}.coil" -o "target/$name" &
    builds+=($!)
done
for build in "${builds[@]}"; do wait "$build"; done
python3 -B testing/object_limits.py
python3 -B testing/rv64_isa.py
