#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
linker=${LLD_LINK:-lld-link}
if ! command -v "$linker" >/dev/null && [[ -z ${LLD_LINK:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/lld-link"
fi
roots=(--fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}")
coil "${roots[@]}" examples/coff.coil >target/win64.obj
coil "${roots[@]}" testing/win64.coil >target/win64-abi.obj
coil "${roots[@]}" testing/platform_vectors.coil -- x86_64-windows >target/win64-vectors.obj
flags=(-target x86_64-pc-windows-msvc)
imports=()
clang "${flags[@]}" -c tests/win64.s -o target/win64-asm.obj
if [[ ${1:-} == --adapter ]]; then
    bash scripts/platform-imports.sh x86_64-windows target/win64
    flags+=(-DCHECK_IMPORTS)
    imports=(target/win64-group.o target/win64-series.o target/win64-memory.o
             target/win64-atomics.o target/win64-atomic-calls.o target/win64-pairs.o)
fi
clang "${flags[@]}" -ffreestanding -fno-stack-protector -O2 -c tests/win64.c -o target/win64-c.obj
"$linker" /machine:x64 /nodefaultlib /entry:run_win64 /subsystem:console \
    /out:target/win64.exe target/win64{,-abi,-c,-asm,-vectors}.obj "${imports[@]}"
python3 tests/coff.py target/win64.obj target/win64.exe target/win64-abi.obj "$@"
# Also produce the DLL consumed by tests/windows.c on native Windows.
"$linker" /machine:x64 /nodefaultlib /dll /noentry /export:run_win64 /export:call_mixed /export:typed_many \
    /out:target/win64.dll target/win64{,-abi,-c,-asm,-vectors}.obj "${imports[@]}"
