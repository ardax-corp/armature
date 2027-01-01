#!/usr/bin/env bash
# Compare the same recursive function from a handwritten graph and Coil's own
# native output, as one reference for the speed of generated code.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
stdlib=${COIL_STDLIB:-../coil-stdlib/src}
flags=(--release --auto-par off --fold-calls off --root "$stdlib")
src=benchmarks/fib/fib.coil
coil targets | sed -n '1p'
coil package "${flags[@]}" "$src" --emit lib -o target/libfib.a
coil --root src --root "$stdlib" benchmarks/fib/emit.coil -- "$(uname -m)" > target/fib-armature.o
cc -O2 -Wall -Wextra -Werror benchmarks/fib/run.c target/fib-armature.o -o target/fib-armature
cc -O2 -Wall -Wextra -Werror -DCOIL_RUNTIME -Itarget benchmarks/fib/run.c target/libfib.a \
    -Wl,--gc-sections -ldl -lgcc_s -lutil -lrt -lpthread -lm -lc -o target/fib-cranelift
python3 benchmarks/fib/compare.py "${1:-20}"
