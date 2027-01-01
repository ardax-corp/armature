#!/usr/bin/env bash
# Follow one variable through folding, inlining, a spill, calls and a join.
# --cross also debugs AArch64 and RV64 programs in QEMU with gdb-multiarch.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C DEBUGINFOD_URLS=
mkdir -p target
work=$(mktemp -d target/value-trace.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
roots=(--root testing --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" --fold-calls off)
flags=(-std=c11 -O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables)
"${COIL:-coil}" package "${roots[@]}" testing/emit_value_trace.coil -o "$work/emit" &
emit=$!
for source in runtime/linux_jit runtime/linux_frames runtime/linux_debug; do
    cc "${flags[@]}" -fPIC -pthread -c "$source.c" -o "$work/${source##*/}.o"
done
cc "${flags[@]}" -fPIC -DJIT -c tests/value_trace.c -o "$work/host.o"
ar rcs "$work/libarmature_jit.a" "$work"/linux_*.o
ar rcs "$work/libtrace_host.a" "$work/host.o"
"${COIL:-coil}" package "${roots[@]}" --allow-memory --allow-dload armature_jit --allow-dload trace_host \
    --link-static "armature_jit=$work/libarmature_jit.a" --link-static "trace_host=$work/libtrace_host.a" \
    testing/value_trace_jit.coil -o "$work/jit"
wait "$emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    "$work/emit" "$arch" >"$work/$arch.o"
    "${LLVM_DWARFDUMP:-llvm-dwarfdump}" --verify "$work/$arch.o" >/dev/null
    compiler=(cc)
    remote=()
    if [[ $arch != x86_64 ]]; then
        compiler=("$arch-linux-gnu-gcc" -static)
        remote=("qemu-$arch" "${GDB_MULTIARCH:-gdb-multiarch}")
    fi
    "${compiler[@]}" "${flags[@]}" tests/value_trace.c "$work/$arch.o" -o "$work/$arch"
    python3 testing/value_trace.py object "$arch" "$work/$arch" "$work/$arch.o" "${remote[@]}"
done
python3 testing/value_trace.py jit x86_64 "$work/jit" "$work/x86_64.o"
