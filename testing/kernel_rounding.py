#!/usr/bin/env python3
"""Check that the kernel report forgives rounding in F32 results and nothing else."""
import struct
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "benchmarks"))
from kernel_inputs import KERNELS, LIMIT, ROUNDED  # noqa: E402
from kernel_report import check  # noqa: E402

FAST = "clang -O3 fast"
ZEROS = bytes(LIMIT)


def accepts(name, found, expected, compiler=FAST):
    try:
        check("x86_64", compiler, name, found, expected)
    except SystemExit:
        return False
    return True


def changed(memory, at, part):
    return memory[:at] + part + memory[at + len(part):]


def word(x):
    return struct.unpack("<I", struct.pack("<f", x))[0]


for name in KERNELS:
    # A wrong integer is often a tiny float, like the index 1.
    wrong = [((1, ZEROS), (0, ZEROS)), ((1 << 32, ZEROS), (0, ZEROS))]
    # The first byte of an input and the last byte of the buffer.
    wrong += [((0, changed(ZEROS, at, b"\x01")), (0, ZEROS)) for at in (0, LIMIT - 1)]
    if name not in ROUNDED:
        wrong.append(((0, changed(ZEROS, 4096, b"\x01")), (0, ZEROS)))
        # Even a result that is a float has to match here.
        wrong.append(((word(1.0000001), ZEROS), (word(1.0), ZEROS)))
    elif ROUNDED[name] is None:
        good = word(3.0), ZEROS
        assert accepts(name, (word(3.000001), ZEROS), good), name
        assert not accepts(name, (word(3.000001), ZEROS), good, "clang -O3"), name
        wrong += [((word(x), ZEROS), good) for x in (3.001, -3.0, float("nan"), float("inf"))]
        wrong.append(((word(3.000001) | 1 << 32, ZEROS), good))
    else:
        at, count = ROUNDED[name]
        end = at + count * 4
        good = changed(ZEROS, at, struct.pack("<f", 3.0) * count)
        near = struct.pack("<f", 3.000001)
        assert accepts(name, (0, changed(good, end - 4, near)), (0, good)), name
        assert not accepts(name, (0, changed(good, at, near)), (0, good), "gcc -O3"), name
        wrong += [((0, changed(good, at, struct.pack("<f", x))), (0, good))
                  for x in (3.001, 0.0, -3.0, float("nan"), float("inf"))]
        wrong += [((0, changed(good, place, b"\x01")), (0, good)) for place in (at - 1, end)]
        wrong.append(((1, changed(good, at, near)), (0, good)))
    for found, expected in wrong:
        assert not accepts(name, found, expected), f"{name} accepted {found[0]:#x} for {expected[0]:#x}"
print(f"{len(KERNELS)} kernels accept rounding only in their F32 results.")
