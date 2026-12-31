#!/usr/bin/env bash
# Compare folded I128 literals to Python's arbitrary-precision arithmetic.
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$PWD/.tools:$PATH"
mkdir -p target
work=$(mktemp -d target/fold-wide.XXXXXXXX)
trap 'rm -rf -- "$work"' EXIT
"${COIL:-coil}" package --fold-calls off --allow-read --root src --root "${COIL_STDLIB:-../coil-stdlib/src}" \
    testing/fold_wide.coil -o "$work/probe"
python3 - "$work" <<'PY'
from pathlib import Path
import random
import subprocess
import sys

work = Path(sys.argv[1])
MASK = (1 << 128) - 1
OPS = """Add Sub Mul And Or Xor Eq LtS LtU Ne LeS LeU GtS GtU GeS GeU
         Shl ShrS ShrU RotL RotR DivS DivU RemS RemU MulHighS MulHighU Chain""".split()


def signed(x, bits):
    sign = 1 << (bits - 1)
    return ((x & (2 * sign - 1)) ^ sign) - sign


def reference(x, y):
    sx, sy = signed(x, 128), signed(y, 128)
    n = y & 127
    # Signed division truncates towards zero. Reduce the quotient to 128
    # bits only after computing the remainder (including MIN / -1).
    if sy:
        q = abs(sx) // abs(sy)
        if (sx < 0) != (sy < 0):
            q = -q
        r = sx - q * sy
        u, v = divmod(x, y)
    else:
        q, r, u, v = -1, sx, -1, x
    return [
        x + y, x - y, x * y, x & y, x | y, x ^ y,
        x == y, sx < sy, x < y, x != y, sx <= sy, x <= y,
        sx > sy, x > y, sx >= sy, x >= y,
        x << n, sx >> n, x >> n,
        (x << n) | (x >> (128 - n)), (x >> n) | (x << (128 - n)),
        q, u, r, v, (sx * sy) >> 128, (x * y) >> 128, (x + y) * (x - y),
    ]


edges = [
    0, 1, -1, 2, -2, 3, -3, 31, 32, 63, 64, 65, 127, 128, 129, -127, -128, -129,
    (1 << 63) - 1, -(1 << 63), 1 << 63, (1 << 64) - 1, 1 << 64, (1 << 64) + 1,
    -(1 << 64), (1 << 127) - 1, -(1 << 127), -(1 << 127) + 1,
    0x0123456789ABCDEFFEDCBA9876543210, 0xAAAAAAAAAAAAAAAA5555555555555555,
]
pairs = [(x, y) for x in edges for y in edges]
rng = random.Random(0x128F01D)
for _ in range(256):
    x, y = rng.getrandbits(128), rng.getrandbits(128)
    short = signed(rng.getrandbits(64), 64)
    pairs.extend([(x, y), (short, y), (x, short), (x, 1 << rng.randrange(128))])

# Bit 0/1 requests a sign-extended single-limb literal for x/y respectively.
cases = []
for x, y in pairs:
    for mask in range(4):
        if mask & 1 and x != signed(x, 64):
            continue
        if mask & 2 and y != signed(y, 64):
            continue
        cases.append((x & MASK, y & MASK, mask))
inputs = work / "inputs"
inputs.write_text("\n".join(
    f"{signed(x, 64)} {signed(x >> 64, 64)} {signed(y, 64)} {signed(y >> 64, 64)} {mask}"
    for x, y, mask in cases
))
data = subprocess.check_output([work / "probe", inputs])
offset = 0
for x, y, mask in cases:
    expected = reference(x, y)
    assert len(expected) == len(OPS)
    for op, value in zip(OPS, expected):
        actual = int.from_bytes(data[offset:offset+16], "little")
        if actual != value & MASK:
            sys.exit(f"{op}({x:#034x}, {y:#034x}) mask={mask} "
                     f"got {actual:#034x}, expected {value & MASK:#034x}")
        offset += 16
if len(data) != offset:
    sys.exit(f"probe wrote {len(data)} bytes, expected {offset}")
print(f"{len(cases)} I128 operand pairs, {offset // 16} folded literals matched Python")
PY
