#!/usr/bin/env bash
# Compare native AOT output. Only the standalone fixture has this call shape.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
flags=(--release --auto-par off --fold-calls off --root "$stdlib")
src=benchmarks/fib/fib.coil
coil targets | sed -n '1p'
coil package "${flags[@]}" "$src" --emit lib -o target/libfib.a
coil dissect "${flags[@]}" --fn fib "$src" > target/fib.mir
# fib is the sole definition and its only calls are the two self calls.
# The symbols table uses different IDs. Fail if the fixture changes shape.
label=$(awk '
    / = call/ {
        if (NF != 5 || $3 != "call.i64" || $4 !~ /^[0-9]+$/ || (n && $4 != id)) exit 1
        id = $4
        n++
    }
    END { if (n != 2) exit 1; print id }
' target/fib.mir) || { echo "expected two recursive I64 calls" >&2; exit 1; }
coil --allow-read --root src --root interface --root adapters --root "$stdlib" benchmarks/fib/emit.coil -- \
    "$(uname -m)" target/fib.mir "$label" > target/fib-armature.o
cc -O2 -Wall -Wextra -Werror benchmarks/fib/run.c target/fib-armature.o -o target/fib-armature
cc -O2 -Wall -Wextra -Werror -DCOIL_RUNTIME -Itarget benchmarks/fib/run.c target/libfib.a \
    -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o target/fib-cranelift
python3 benchmarks/fib/compare.py "${1:-20}"
