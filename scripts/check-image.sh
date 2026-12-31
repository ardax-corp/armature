#!/usr/bin/env bash
# Run a statically placed flat image with separate RX, R and RW mappings.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH" LC_ALL=C
mkdir -p target
work=$(mktemp -d target/image.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    examples/image.coil -o "$work/emit"

targets=(x86_64)
if [[ ${1:-} == --cross ]]; then targets+=(aarch64 riscv64); fi
for arch in "${targets[@]}"; do
    run=()
    # Distribution Clang defaults can place a build-id note on top of the
    # fixed data address in this freestanding linker script.
    flags=(--target="$arch-linux-gnu" -fuse-ld=lld -O2 -Wall -Wextra -Werror
           -ffreestanding -fno-stack-protector -fno-pic -nostdlib -static -Wl,--build-id=none -Wl,-z,max-page-size=4096)
    if [[ $arch != x86_64 ]]; then run=("qemu-$arch"); fi
    if [[ $arch == riscv64 ]]; then flags+=(-march=rv64imfd -mabi=lp64d -mcmodel=medany); fi
    for placement in low high; do
        "$work/emit" "$arch" "$placement" >"$work/flat.bin"
        "$work/emit" "$arch" "$placement" --layout >"$work/layout"
        read -r base host delta ro rw size entry get step counter last <"$work/layout"
        [[ $(wc -c <"$work/flat.bin") -eq $size ]]
        ((base % 4096 == 0 && ro % 4096 == 0 && rw % 4096 == 0 && size % 4096 == 0))
        ((entry < ro && get < ro && ro <= step && step + 8 <= rw && step % 32 == 0))
        ((rw <= counter && counter + 8 <= last && last + 8 <= size && counter % 16 == 0 && last % 64 == 0))

        # Both far addresses belong in the read-only GOT. Calls and
        # address-taking must share a single slot for the same import.
        python3 - "$work/flat.bin" "$ro" "$rw" "$host" "$delta" <<'PYTHON'
from pathlib import Path
import sys

start, end, *imports = map(int, sys.argv[2:])
table = Path(sys.argv[1]).read_bytes()[start:end]
for address in imports:
    assert table.count(address.to_bytes(8, "little")) == 1, hex(address)
PYTHON

        # Link the harness around the bytes. Only Armature resolves the
        # image's internal calls, far imports and data references.
        cat >"$work/layout.ld" <<LINK
ENTRY(_start)
PHDRS {
    harness PT_LOAD FLAGS(5);
    code PT_LOAD FLAGS(5);
    constants PT_LOAD FLAGS(4);
    writable PT_LOAD FLAGS(6);
    callback PT_LOAD FLAGS(5);
    state PT_LOAD FLAGS(6);
}
SECTIONS {
    .text 0x1000000 : { *(.text*) *(.rodata*) } :harness
    .image_code $base : { *(.image_code) } :code
    .image_const $base + $ro : { *(.image_const) } :constants
    .image_data $base + $rw : { *(.image_data) } :writable
    .host_code $host : { *(.host_code) } :callback
    .host_data $delta : { *(.host_data) } :state
    ASSERT(host_step == $host && host_delta == $delta, "import placement")
    run_image = $base + $entry;
    get_step = $base + $get;
    image_step = $base + $step;
    image_counter = $base + $counter;
    image_last = $base + $last;
}
LINK
        clang "${flags[@]}" -Wl,-T,"$work/layout.ld" -DHOST_STEP="$host" \
            -DIMAGE_FILE="\"$work/flat.bin\"" -DRO="$ro" -DRW="$rw" \
            tests/image.c tests/image.S -o "$work/run"
        "${run[@]}" "$work/run"
    done
    echo "$arch flat image passed at both bases"
done
