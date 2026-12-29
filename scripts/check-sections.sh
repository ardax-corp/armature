#!/usr/bin/env bash
# Compare against the objects and trap handler produced by check-adapter.sh.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
mkdir -p target
coil package --release --fold-calls off --allow-read --root src --root adapters --root "$stdlib" \
    adapters/native.coil -o target/test-section
for fixture in integer floating boolean select recursion group numeric; do
    coil compile --auto-par off --fold-calls off --root "$stdlib" \
        "adapters/fixtures/$fixture.coil" -o "target/$fixture.ccoil"
done
python3 -B testing/sections.py
host=$(uname -m)
cc -std=c11 -O2 -Wall -Wextra -Werror tests/section_calls.c \
    "target/$host-branch_sum.o" "target/$host-group.o" "target/$host-numeric.o" -o target/check-sections
target/check-sections
