"""Reject managed nested accesses that lose the parent, row or payload."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import lane, mutation_fixture
from wide_managed import bad_shapes, body, drop, keep
from wide_writes import write


SHAPE = (2, 0, 0)  # (int, Item, bool)


def index(dst, parent, key):
    return struct.pack("<B3IB", 9, dst, parent, key, 0)


def read_row(emitter, archive, work):
    # Borrow the row from v0, then transfer only the managed field v5.
    outer = index(3, 0, 1)
    inner = lane((4, 5, 6), 3, 2, SHAPE)
    retain = keep(10, 5)
    record = body(5, outer, inner, retain)
    emit = mutation_fixture(emitter, archive, work, "get_row", record,
                            "--defer", "queue_cleanup")
    for shape in bad_shapes(2):
        emit(f"read mask {shape}", body(5, outer, lane((4, 5, 6), 3, 2, shape), retain))
    emit("read from parent", body(5, outer, lane((4, 5, 6), 0, 2, SHAPE), retain))
    emit("redefine borrowed row", body(3, outer, lane((4, 3, 6), 3, 2, SHAPE), keep(10, 3)))
    emit("omit retain", body(5, outer, inner))
    emit("drop borrowed item", body(5, outer, inner, drop(10, 5)))
    emit("retain token aliases bool", body(5, outer, inner, keep(6, 5)))
    for other in (0, 3):
        emit(f"return v{other}", body(other, outer, inner, retain))
        emit(f"transfer v{other}", body(other, outer, inner, keep(10, other)))


def writes(emitter, archive, work):
    for name, row, result, flag, field, owner in (
        ("push_row", 3, 7, 6, None, None),
        ("push_field", 9, 11, 10, (5, 6, 8), None),
        ("set_row", 7, 13, 4, None, 15),
        ("set_field", 16, 17, 4, (9, 10, 15), 21),
    ):
        # Only the incoming Item can be used for the managed column.
        # The temporary row owner in a store is independent of that loan.
        item, column = (2, None) if owner is None else (3, 2)
        fields = (1, item, flag)
        operation = write(result, fields, row, column, SHAPE)
        if owner is None:
            record = struct.pack("<BQI", 2, 1, flag) + operation
        else:
            retain = keep(owner, row)
            cast = struct.pack("<BBBII", 6, 2, 0, owner + 1, row)
            home = struct.pack("<B3I", 34, owner + 2, 0, owner + 1)
            reset = struct.pack("<BQI", 0, 0, owner + 4)
            clear = struct.pack("<B3I", 34, owner + 5, 0, owner + 4)
            release = drop(owner + 3, row)
            record = retain + cast + home + operation + reset + clear + release
        stale = [0, row]
        if field:
            before, detached, after = field
            reload = struct.pack("<B3I", 11, after, 0, 0)
            fetch = index(row, after, 1)
            record = reload + fetch + record
            stale.extend(field)
        emit = mutation_fixture(emitter, archive, work, name, record,
                                "--defer", "queue_cleanup")

        def reject(label, old, new):
            assert record.count(old) == 1
            emit(label, record.replace(old, new))

        for shape in bad_shapes(2):
            reject(f"write mask {shape}", operation, write(result, fields, row, column, shape))
        for other in stale:
            bad = (1, other, flag)
            reject(f"store v{other} as Item", operation, write(result, bad, row, column, SHAPE))
        for other in (item, *stale):
            if other == row:
                continue
            reject(f"target v{other}", operation, write(result, fields, other, column, SHAPE))
            if owner is not None:
                reject(f"retain v{other}", retain, keep(owner, other))
                reject(f"release v{other}", release, drop(owner + 3, other))
        if field:
            reject("reload wrong parent", reload, struct.pack("<B3I", 11, after, item, 0))
            reject("reload wrong slot", reload, struct.pack("<B3I", 11, after, 0, 1))
            for other in (before, detached):
                reject(f"fetch through v{other}", fetch, index(row, other, 1))
            if column is not None:
                reject("reload different row", fetch, index(row, after, column))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        archive = directory / "wide_nested.ccoil"
        read_row(sys.argv[1], archive, Path(tmp))
        writes(sys.argv[1], archive, Path(tmp))
