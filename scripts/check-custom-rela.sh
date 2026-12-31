#!/usr/bin/env bash
# Cross-link a tiny external LoongArch64 encoder without a sysroot.
set -euo pipefail
cd "$(dirname "$0")/.."
export LC_ALL=C
export PATH="$PWD/.tools:$PATH"
linker=${LD_LLD:-ld.lld}
if ! command -v "$linker" >/dev/null && [[ -z ${LD_LLD:-} ]] && command -v rustc >/dev/null; then
    linker="$(rustc --print target-libdir)/../bin/gcc-ld/ld.lld"
fi
mkdir -p target
work=$(mktemp -d target/custom-rela.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --release --fold-calls off --root src \
    --root "${COIL_STDLIB:-../coil-stdlib/src}" examples/custom-rela.coil -o "$work/emit"
for name in caller callee; do
    "$work/emit" "$name" > "$work/$name.o"
done
readelf -rW "$work/caller.o" > "$work/relocs"
grep -E 'R_LARCH_B26 .* increase \+ 0$' "$work/relocs"
grep -E 'R_LARCH_64 .* check \+ 8$' "$work/relocs"
"$linker" -static -e _start "$work/caller.o" "$work/callee.o" -o "$work/app"
readelf --debug-dump=decodedline "$work/app" > "$work/lines"
start=$(readelf -Ws "$work/app" | awk '$8 == "_start" {print $2}')
pc=$(awk '$1 == "demo.coil" && $2 == 2 {print $3}' "$work/lines")
[[ -n $start && -n $pc && $((16#$start + 4)) == "$((pc))" ]]
if command -v llvm-dwarfdump >/dev/null; then
    llvm-dwarfdump --verify "$work/app"
fi
qemu-loongarch64 "$work/app"
echo "LoongArch64 custom call, address and DWARF relocations passed"
