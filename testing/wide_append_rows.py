"""Reject appends that lose the detached row or bypass a field reload."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import mutation_fixture
from wide_writes import write


def check(emitter, archive, work):
    # A direct CowIndex yields v3. A field CowIndex may move the backing
    # vector, so the field form must reload v8 and index it to obtain v9.
    unique = struct.pack("<BIIBI", 14, 3, 0, 1, 0)
    first = struct.pack("<B3I", 11, 5, 0, 0)
    reload = struct.pack("<B3I", 11, 8, 0, 0)
    index = struct.pack("<B3IB", 9, 9, 8, 1, 0)
    for name, row, flag, result, outer, detached in (
        ("append_at", 3, 6, 7, 0, 3),
        ("append_field", 9, 10, 11, 5, 6),
    ):
        detach = struct.pack("<B3I", 58, detached, outer, 1)
        prefix = detach if name == "append_at" else unique + first + detach + reload + index
        enabled = struct.pack("<BQI", 2, 1, flag)
        fields = (1, flag, 2)
        push = write(result, fields, row)
        count = 4 if name == "append_at" else 8
        record = struct.pack("<I", count) + prefix + enabled + push
        emit = mutation_fixture(emitter, archive, work, name, record)

        # Some producers keep the post-CowIndex safepoint. Its result
        # is a separate ID, never the target of the borrowed append.
        point = struct.pack("<BII", 15, detached + 1, detached)
        barrier = struct.pack("<I", count + 1) + record[4:].replace(detach, detach + point)
        emit("post-detach safepoint", barrier, valid=True)
        emit("wrong safepoint", barrier.replace(point, struct.pack("<BII", 15, detached + 1, 0)))
        emit("append to safepoint", barrier.replace(push, write(result, fields, detached + 1)))

        def reject(label, old, new):
            assert record.count(old) == 1
            emit(label, record.replace(old, new))

        for helper in ("coil_native_cow_index", "coil_native_lane_push_wide"):
            emit(f"reserved panic hook {helper}", record, hook=helper)
        reject("detach scalar", detach, struct.pack("<B3I", 58, detached, 1, 1))
        reject("heap index", detach, struct.pack("<B3I", 58, detached, outer, outer))
        reject("release borrowed row", enabled, struct.pack("<BIIB", 53, flag, row, 0))
        reject("unbalanced retain", enabled, struct.pack("<BIIB", 52, flag, row, 0))
        reject("overwrite row", push, write(row, fields, row))
        reject("append to argument", push, write(result, fields, 0))
        for value in (row, outer, result):
            reject(f"heap field v{value}", push, write(result, (1, flag, value), row))
        for mask in ((1, 0, 0), (0, 2, 0), (0, 0, 4)):
            reject(f"shaped push {mask}", push, write(result, fields, row, shape=mask))

        if name == "append_field":
            for helper in ("coil_native_cow_field", "coil_native_index"):
                emit(f"reserved panic hook {helper}", record, hook=helper)
            reject("nonunique field", unique, struct.pack("<BIIBI", 14, 3, 0, 0, 0))
            reject("wrong unique slot", unique, struct.pack("<BIIBI", 14, 3, 0, 1, 1))
            reject("wrong original slot", first, struct.pack("<B3I", 11, 5, 0, 1))
            reject("wrong detach parent", detach, struct.pack("<B3I", 58, 6, 0, 1))
            reject("wrong reload owner", reload, struct.pack("<B3I", 11, 8, 5, 0))
            reject("wrong reload slot", reload, struct.pack("<B3I", 11, 8, 0, 1))
            reject("stale vector", index, struct.pack("<B3IB", 9, 9, 5, 1, 0))
            reject("wrong reload index", index, struct.pack("<B3IB", 9, 9, 8, 2, 0))
            reject("invalid index flag", index, struct.pack("<B3IB", 9, 9, 8, 1, 2))
            for other in (3, 5, 6, 8):
                reject(f"append to v{other}", push, write(result, fields, other))

            # Make v2 another I64, so either argument passes the index
            # width check. The reload must still use v1 from CowIndex.
            header = name.encode() + struct.pack("<II3B", 0, 18, 3, 0, 1)
            tmp = Path(tempfile.mkdtemp(dir=work))
            emit = mutation_fixture(emitter, archive, tmp, name, header)
            integer = header[:-1] + b"\0"
            emit("integer payload", integer, valid=True)
            other_index = struct.pack("<B3IB", 9, 9, 8, 2, 0)
            _, tail = (tmp / f"{name}.cnmir").read_bytes().split(integer)
            emit("different I64 index", integer,
                 suffix=tail.replace(record, record.replace(index, other_index)))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_append_rows.ccoil", Path(tmp))
