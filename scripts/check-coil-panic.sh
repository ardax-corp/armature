#!/usr/bin/env bash
# Standalone wrapper contract with no Coil installation or runtime dependency.
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p target
work=$(mktemp -d target/coil-panic.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
flags=(-std=c++17 -O2 -Wall -Wextra -Werror -Iadapters -fomit-frame-pointer)
"${CXX:-c++}" "${flags[@]}" tests/coil_panic.cpp -o "$work/native"
"$work/native"
echo "Native Coil panic wrapper passed"
if [[ ${1:-} != --cross ]]; then exit 0; fi
for arch in aarch64 riscv64; do
    "$arch-linux-gnu-g++" "${flags[@]}" -static tests/coil_panic.cpp -o "$work/$arch"
    "qemu-$arch" "$work/$arch"
    echo "$arch Coil panic wrapper passed"
done
