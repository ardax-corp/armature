#!/usr/bin/env bash
# Explicitly test the V profile on several hardware vector lengths.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
coil package --release --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/vector.coil -o target/test-rvv
target/test-rvv riscv64 >target/rvv-base.o
target/test-rvv riscv64+v >target/rvv-vector.o
clang --target=riscv64-linux-gnu -march=rv64imfd -mabi=lp64d -fuse-ld=lld \
    -O2 -Wall -Wextra -Werror -ffreestanding -fno-stack-protector -nostdlib -static \
    -Wl,-e,_start tests/rvv.c tests/vector_value.c target/rvv-vector.o -o target/rvv-check
LC_ALL=C python3 -B testing/rvv_check.py
for bits in 128 256 512; do
    qemu-riscv64 -cpu "rv64,v=true,vlen=$bits,vext_spec=v1.0" target/rvv-check || {
        status=$?
        echo "RVV failure with VLEN=$bits (tests/rvv.c line or exit code $status)" >&2
        exit "$status"
    }
    echo "RVV kernels, loops and C calls passed with VLEN=$bits"
done
