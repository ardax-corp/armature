"""Reject malformed wide lane pushes and stores before emitting any code."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import mutation_fixture


def write(dest, fields, array=0, index=None, shape=(0, 0, 0)):
    header = (47, dest, array) if index is None else (46, dest, array, index)
    first, second, *more = fields
    return struct.pack(f"<B{len(header) + len(fields)}I3Q", *header, first, second,
                       len(more), *more, *shape)


def check(emitter, archive, work):
    for name, dest, ids, index, helper in (
        ("append3", 4, (1, 2, 3), None, "coil_native_lane_push_wide"),
        ("replace3", 5, (2, 3, 4), 1, "coil_native_lane_store_wide"),
    ):
        record = write(dest, ids, index=index)
        emit = mutation_fixture(emitter, archive, work, name, record)
        emit("reserved hook", record, hook=helper)
        emit("numeric destination", write(1, ids, index=index))
        emit("numeric array", write(dest, ids, array=1, index=index))
        if index is not None:
            for bad in (0, 3, 4, 0xffffffff):
                emit(f"invalid index v{bad}", write(dest, ids, index=bad))

        for pos in range(3):
            # v0 is a heap reference and v6 is defined after the write.
            for bad in (0, 6, 0xffffffff):
                changed = list(ids)
                changed[pos] = bad
                emit(f"invalid field {pos} v{bad}", write(dest, changed, index=index))
            for bit in (1, 1 << 63):
                masks = [0, 0, 0]
                masks[pos] = bit
                emit(f"mask {pos} bit {bit}", write(dest, ids, index=index, shape=masks))

        count_at = len(record) - struct.calcsize("<II3Q")
        for count in (0, 2, 15, 0xffffffff):
            changed = bytearray(record)
            struct.pack_into("<I", changed, count_at, count)
            emit(f"wrong extra count {count}", changed)
        for end in (count_at + 3, count_at + 7, len(record) - 1):
            emit(f"truncated at {end}", record[:end], suffix=b"")

    # Repeated input words are valid. A seventeenth scalar is not.
    for name, dest, ids, index in (
        ("append16", 16, (1, *range(3, 16), 1, 2), None),
        ("replace16", 17, (2, *range(4, 17), 2, 3), 1),
    ):
        emit = mutation_fixture(emitter, archive, work, name, write(dest, ids, index=index))
        emit("seventeenth field", write(dest, (*ids, ids[0]), index=index))
        emit("heap reference at end", write(dest, (*ids[:-1], 0), index=index))
        if index is not None:
            # The first two integers must not trigger the pair option path.
            emit("pair option mask", write(dest, ids, index=index, shape=(0, 2, 0)))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_writes.ccoil", Path(tmp))
