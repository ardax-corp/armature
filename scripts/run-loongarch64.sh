#!/usr/bin/env bash
# Run in a Debian trixie environment with the GNU cross compiler and qemu-user.
set -euo pipefail
cd "$(dirname "$0")/.."
d=target/loongarch64
cc=${CC:-loongarch64-linux-gnu-gcc}
cxx=${CXX:-loongarch64-linux-gnu-g++}
guest=(qemu-loongarch64 -L "${LOONGARCH_SYSROOT:-/usr/loongarch64-linux-gnu}")
for name in data loongarch64 precision variadic tail_calls; do
    "$cc" -O2 -DNATIVE_TEST "tests/$name.c" "$d/$name.o" -o "$d/$name"
    "${guest[@]}" "$d/$name"
    echo "$name passed on LoongArch64"
done
"$cxx" -std=c++17 -O1 -fasynchronous-unwind-tables tests/graph_cleanup.cpp "$d/graph_cleanup.o" -o "$d/graph"
"${guest[@]}" "$d/graph"
"$cc" -O2 -Wall -Wextra -Werror -c runtime/linux_jit.c -o "$d/jit.o"
"$cc" -O2 -Wall -Wextra -Werror -c runtime/linux_frames.c -o "$d/frames.o"
"$cxx" -std=c++17 -O1 -Iruntime -I"$d" tests/jit_cleanup_image.cpp \
    examples/jit_cleanup_host.cpp "$d/jit.o" "$d/frames.o" -lgcc_s -o "$d/cleanup"
"${guest[@]}" "$d/cleanup" "$d/jit_cleanup_image.o"
echo "LoongArch64 object and JIT cleanup passed"
for name in vector_compare loongarch64_simd atomic_contention; do
    "$cc" -O2 -pthread "tests/$name.c" "$d/$name.o" "$d/jit.o" -lm -o "$d/$name"
    "${guest[@]}" "$d/$name"
    echo "$name passed on LoongArch64"
done
loongarch64-linux-gnu-objdump -d "$d/vector_compare.o" >"$d/lsx.txt"
loongarch64-linux-gnu-objdump -d "$d/loongarch64_simd.o" >"$d/lasx.txt"
grep -Fq 'vfcmp.ceq.s' "$d/lsx.txt"
grep -Fq 'xvadd.w' "$d/lasx.txt"
