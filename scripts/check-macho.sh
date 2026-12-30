#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
coil --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" examples/macho.coil >target/macho.o
linker=${LD64_LLD:-ld64.lld}
if ! command -v "$linker" >/dev/null && [[ -z ${LD64_LLD:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/ld64.lld"
fi
clang -target x86_64-apple-macos11 -ffreestanding -fno-stack-protector -O2 \
    -c tests/macho.c -o target/macho-c.o
"$linker" -arch x86_64 -platform_version macos 11.0 11.0 -e _run_macho \
    -o target/macho-linked target/macho-c.o target/macho.o
python3 tests/macho.py target/macho.o target/macho-linked
