#!/usr/bin/env bash
# Cross-link a freestanding PE and check both it and the JIT fixture.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
linker=${LLD_LINK:-lld-link}
if ! command -v "$linker" >/dev/null && [[ -z ${LLD_LINK:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/lld-link"
fi
coil --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/windows_arm64.coil >target/windows-arm64.bin
python3 tests/windows_arm64.py extract
clang --target=aarch64-pc-windows-msvc -O2 -ffreestanding -fno-stack-protector \
    -c tests/windows_arm64.c -o target/windows-arm64-c.obj
"$linker" /machine:arm64 /nodefaultlib /entry:run /subsystem:console \
    /out:target/windows-arm64.exe target/windows-arm64.obj target/windows-arm64-c.obj
python3 tests/windows_arm64.py check
