#!/usr/bin/env bash
# Exact integer and IEEE bit patterns, including signaling NaN payloads.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/fold-unary.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/fold_unary.coil -o "$work/emit"
python3 - "$work" <<'PY'
from pathlib import Path
import sys

work = Path(sys.argv[1])
# Adjacent values become I128 limbs. Include equal pairs and both signed limits.
inputs = [0, 0, 1, -1, -1, 2**31-1, 2**31, 2**32-1, 2**32, -(2**63), 2**63-1,
          0x0123456789abcdef, 0x7f800000, 0xff800000, 0x7f800037, 0xff800037,
          0xffc12345, 0x7ff0000000000000, 0x7ff0000000000037,
          0x7ff0000000000037 - 2**63, 0x7ff8123400005678 - 2**63]
work.joinpath("inputs").write_text("".join(f"{v}\n" for v in inputs))

def integers(x, width):
    swap = int.from_bytes(x.to_bytes(width // 8, "little"), "big")
    ctz = (x & -x).bit_length() - 1 if x else width
    return swap, width - x.bit_length(), ctz, bin(x).count("1")

expected = [1, 0]  # !false, !true
for width in (32, 64):
    sign = 1 << (width - 1)
    for value in inputs:
        x = value & (2 * sign - 1)
        expected.extend(integers(x, width))
        expected.extend((x, x, x ^ sign, x & ~sign))

mask = (1 << 64) - 1
for lo, hi in zip(inputs, inputs[1:] + inputs[:1]):
    signed = lo % (1 << 128)
    pair = ((hi & mask) << 64) | (lo & mask)
    for x in (signed, pair):
        for value in integers(x, 128):
            expected.extend((value & mask, value >> 64))
    expected.extend((signed == pair, lo < ((hi << 64) | (lo & mask)), signed < pair))

for a, ah, b, bh in [(-1, -1, -1, -1), (0, -(1 << 63), -1, -1), (-1, 1, 0, 0),
                     (1, -4, -3, 0), (-1, (1 << 62) + 1, -7, -2)]:
    x = (ah << 64) | (a & mask)
    y = (bh << 64) | (b & mask)
    u, v = x % (1 << 128), y % (1 << 128)
    qu, ru = divmod(u, v) if v else (-1, u)
    qs = abs(x) // abs(y) if y else -1
    if y and (x < 0) != (y < 0):
        qs = -qs
    n = y & 127
    for value in (x + y, x - y, x * y, u * v >> 128, x * y >> 128,
                  qu, ru, qs, x - qs * y, (u >> n) | (u << (128 - n)), x >> n):
        expected.extend((value & mask, (value >> 64) & mask))

work.joinpath("oracle.h").write_text(
    "static const word expected[] = {\n" +
    "".join(f"    0x{v:x}ULL,\n" for v in expected) + "};\n")
PY
cat >"$work/check.c" <<'C'
typedef unsigned long long word;
#include "oracle.h"
typedef word *batch(word *);
extern batch literal_ops, folded_ops;
#define COUNT (sizeof expected / sizeof *expected)
_Alignas(16) static word actual[COUNT + 1];

int main(void) {
    batch *variants[] = {literal_ops, folded_ops};
    for (unsigned k = 0; k < 2; ++k) {
        for (unsigned i = 0; i < COUNT; ++i) actual[i] = ~expected[i];
        actual[COUNT] = 17;
        if (variants[k](actual) != actual || actual[COUNT] != 17) return 1;
        for (unsigned i = 0; i < COUNT; ++i)
            if (actual[i] != expected[i]) return 2 + k;
    }
    return 0;
}
C
mapfile -t inputs <"$work/inputs"
for arch in x86_64 aarch64 riscv64 riscv64+v x86_64-macos aarch64-macos x86_64-windows; do
    "$work/emit" "$arch" "${inputs[@]}" >"$work/$arch.o"
    if [[ $arch != *-* && ( ${arch%+v} == "$(uname -m)" || ${1:-} == --cross ) ]]; then
        scripts/run-linux-fixture.sh "${arch%+v}" "$work/run" "$work/check.c" "$work/$arch.o"
        echo "$arch literal bit operations and wide arithmetic passed"
    fi
done
