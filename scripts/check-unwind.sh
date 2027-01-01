#!/usr/bin/env bash
# Run the host libgcc walk and C++ exception test. --cross adds guest
# walks and throws using the Debian/Ubuntu cross toolchains and QEMU.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
"${COIL:-coil}" package --fold-calls off --root examples --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/unwind.coil -o target/emit-unwind
host=$(uname -m)
flags=(-O2 -Wall -Wextra -Werror -fasynchronous-unwind-tables -fomit-frame-pointer)
for arch in x86_64 aarch64 riscv64; do
    obj=target/$arch-eh.o
    target/emit-unwind "$arch" >"$obj"
    readelf -wf "$obj" > "target/$arch-eh.txt"
    test "$(grep -c ' FDE ' "target/$arch-eh.txt")" -eq 4
    if [[ $arch == "$host" ]]; then
        cc "${flags[@]}" tests/unwind.c "$obj" -o target/check-eh
        target/check-eh
        c++ "${flags[@]}" tests/unwind.cpp "$obj" -o target/check-throw
        target/check-throw
    elif [[ ${1:-} == --cross ]]; then
        "$arch-linux-gnu-gcc" "${flags[@]}" -static tests/unwind.c "$obj" -o "target/$arch-eh"
        "qemu-$arch" "target/$arch-eh"
        "$arch-linux-gnu-g++" "${flags[@]}" -static tests/unwind.cpp "$obj" -o "target/$arch-throw"
        "qemu-$arch" "target/$arch-throw"
    fi
done
