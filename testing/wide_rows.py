"""Reject invalid inner row borrows and unbalanced detached row writes."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import lane, mutation_fixture
from wide_writes import write


def check(emitter, archive, work):
    def fixture(name, record):
        return mutation_fixture(emitter, archive, work, name, record,
                                "--defer", "queue_cleanup")

    def mutations(name, record):
        emit = fixture(name, record)

        def reject(label, old, new):
            assert record.count(old) == 1
            emit(label, record.replace(old, new))

        return reject

    # The outer index borrows v3. Its immediate lane read must use that
    # row, even though the outer vector v0 is also a valid heap argument.
    outer = struct.pack("<B3IB", 9, 3, 0, 1, 0)
    for name, width in (("weight_at", 3), ("flag_at", 16)):
        ids = tuple(range(4, 4 + width))
        inner = lane(ids, 3, 2)
        emit = fixture(name, outer + inner)
        emit("non-vector input", struct.pack("<B3IB", 9, 3, 1, 1, 0) + inner)
        emit("heap outer index", struct.pack("<B3IB", 9, 3, 0, 0, 0) + inner)
        emit("read outer vector", outer + lane(ids, 0, 2))
        emit("heap inner index", outer + lane(ids, 3, 3))
        emit("redefine borrowed row", outer + lane((*ids[:-1], 3), 3, 2))
        for mask in ((1, 0, 0), (0, 2, 0), (0, 0, 1)):
            emit(f"shaped read {mask}", outer + lane(ids, 3, 2, mask))

    for name, row, token, fields in (
        ("change_at", 7, 13, (1, 4, 3)),
        ("mark_at", 19, 38, (1, *range(4, 17), 2, 3)),
    ):
        # Match the entire lifetime so each mutation changes just one use.
        # The safepoint result must not replace the detached row's owner.
        point = row + 1
        keep, alias, root, drop, zero, clear = range(token + 2, token + 8)
        detach = struct.pack("<B3I", 58, row, 0, 1)
        barrier = struct.pack("<BII", 15, point, row)
        retain = struct.pack("<BIIB", 52, keep, row, 0)
        cast = struct.pack("<BBBII", 6, 2, 0, alias, row)
        home = struct.pack("<B3I", 34, root, 0, alias)
        store = write(token, fields, row, 2)
        reset = struct.pack("<BQI", 0, 0, zero)
        unroot = struct.pack("<B3I", 34, clear, 0, zero)
        release = struct.pack("<BIIB", 53, drop, row, 0)
        record = detach + barrier + retain + cast + home + store + reset + unroot + release
        reject = mutations(name, record)
        reject("invalid outer index", detach, struct.pack("<B3I", 58, row, 0, 0))
        reject("wrong safepoint", barrier, struct.pack("<BII", 15, point, 0))
        for other in (0, point):
            reject(f"retain v{other}", retain, struct.pack("<BIIB", 52, keep, other, 0))
            reject(f"root v{other}", cast, struct.pack("<BBBII", 6, 2, 0, alias, other))
            reject(f"store into v{other}", store, write(token, fields, other, 2))
            reject(f"release v{other}", release, struct.pack("<BIIB", 53, drop, other, 0))
        reject("wrong root", home, struct.pack("<B3I", 34, root, 0, 1))
        reject("wrong cleanup slot", unroot, struct.pack("<B3I", 34, clear, 1, zero))
        reject("nonzero cleanup", reset, struct.pack("<BQI", 0, 1, zero))
        reject("retain instead of release", release, struct.pack("<BIIB", 52, drop, row, 0))
        reject("read owner as index", store, write(token, fields, row, alias))
        for value in (row, alias, keep, root):
            reject(f"owner as field v{value}", store, write(token, (*fields[:-1], value), row, 2))
        for mask in ((1, 0, 0), (0, 2, 0), (0, 0, 1)):
            reject(f"shaped store {mask}", store, write(token, fields, row, 2, mask))

    # Detachment can move both levels of a class field. Reload v15 from
    # the original field, then root and update only the freshly read v16.
    reload = struct.pack("<B3I", 11, 15, 0, 0)
    index = struct.pack("<B3IB", 9, 16, 15, 1, 0)
    retain = struct.pack("<BIIB", 52, 21, 16, 0)
    cast = struct.pack("<BBBII", 6, 2, 0, 22, 16)
    home = struct.pack("<B3I", 34, 23, 0, 22)
    store = write(17, (1, 4, 3), 16, 2)
    reject = mutations("change_field", reload + index + retain + cast + home + store)
    reject("wrong field owner", reload, struct.pack("<B3I", 11, 15, 9, 0))
    reject("wrong field slot", reload, struct.pack("<B3I", 11, 15, 0, 1))
    reject("stale vector", index, struct.pack("<B3IB", 9, 16, 9, 1, 0))
    reject("different row", index, struct.pack("<B3IB", 9, 16, 15, 2, 0))
    reject("retain detach result", retain, struct.pack("<BIIB", 52, 21, 10, 0))
    reject("root detach result", cast, struct.pack("<BBBII", 6, 2, 0, 22, 10))
    reject("write detach result", store, write(17, (1, 4, 3), 10, 2))
    reject("write outer vector", store, write(17, (1, 4, 3), 15, 2))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_rows.ccoil", Path(tmp))
