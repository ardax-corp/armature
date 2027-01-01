"""Validate wide scalar lane literals before emitting any code."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import mutation_fixture


def literal(dest, width, ids, mask=0, count=None):
    # Format 35 encodes two implicit fields and counts individual words.
    size = len(ids) if count is None else count
    return struct.pack(f"<BIBQBI{len(ids)}II", 16, dest, 9, mask, width - 2, size, *ids, 0)


def check(emitter, archive, work):
    ids = (0, 1, 2, 0, 3, 5)
    record = literal(6, 3, ids)
    retain = struct.pack("<BIIB", 52, 8, 6, 0)
    emit = mutation_fixture(emitter, archive, work, "make3", record + retain)
    emit("numeric result", literal(0, 3, ids) + retain)
    emit("out-of-range result", literal(0xffffffff, 3, ids) + retain)
    emit("release instead of retain", record + struct.pack("<BIIB", 53, 8, 6, 0))
    emit("retain different heap value", record + struct.pack("<BIIB", 52, 8, 7, 0))
    emit("nonempty allocation trailer", record[:-4] + struct.pack("<I", 1) + retain)

    for bit in (1, 1 << 32, 1 << 63):
        emit(f"mask {bit}", literal(6, 3, ids, mask=bit) + retain)
    for pos in range(len(ids)):
        # v6 is the heap result. v8 is a boolean only defined by the retain.
        for value in (6, 0xffffffff):
            changed = list(ids)
            changed[pos] = value
            emit(f"field {pos} v{value}", literal(6, 3, changed) + retain)
    emit("forward boolean", literal(6, 3, (0, 8, 2, 0, 3, 5)) + retain)

    # Keep complete records so a malformed layout cannot be rejected merely
    # because the next instruction starts in the wrong place.
    for width in range(3, 18):
        row = (0, 1, 2) + (0,) * (width - 3)
        emit(f"width {width}", literal(6, width, row * 2) + retain, valid=width <= 16)
    for n in (1, 2, 4, 5):
        emit(f"partial last row {n}", literal(6, 3, ids[:n]) + retain)
    emit("over frame budget", literal(6, 3, (0, 1, 2) * 4097) + retain)
    for count in (9, 0xffffffff):
        emit(f"forged count {count}", literal(6, 3, ids, count=count) + retain)
    for end in (14, 18, 22, len(record) - 1):
        emit(f"truncated at {end}", record[:end], suffix=b"")

    # An empty literal still needs a supported width and scalar layout.
    emit = mutation_fixture(emitter, archive, work, "empty3", literal(0, 3, ()))
    for width in (17, 257):
        emit(f"empty width {width}", literal(0, width, ()))
    emit("empty masked", literal(0, 3, (), mask=1), valid=True)
    emit("empty mask outside row", literal(0, 3, (), mask=8))

    ids = (0, *range(3, 16), 1, 2, *range(15, 2, -1), 0, 29, 31)
    emit = mutation_fixture(emitter, archive, work, "make16", literal(32, 16, ids))
    for column in range(16):
        # The second row must repeat the first row's type at every column.
        changed = list(ids)
        changed[16 + column] = 1 if column < 14 else 0
        emit(f"mixed column {column}", literal(32, 16, changed))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_alloc.ccoil", Path(tmp))
