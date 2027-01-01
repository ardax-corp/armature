"""Check the shape and ownership of loop-carried wide lane builders."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_alloc import literal
from wide_lanes import mutation_fixture
from wide_writes import write


def check(emitter, archive, work):
    def fixture(name, record):
        # The selector requires a fresh path for each original record.
        directory = Path(tempfile.mkdtemp(dir=work))
        return mutation_fixture(emitter, archive, directory, name, record,
                                "--defer", "queue_cleanup")

    for name, owner, result, ids in (
        ("build3", 17, 12, (6, 1, 2)),
        ("build16", 30, 25, (6, *range(10, 22), 0, 1, 2)),
    ):
        width = len(ids)
        emit = fixture(name, literal(3, width, ()))
        for bad in (2, 4, 17):
            emit(f"allocation width {bad}", literal(3, bad, ()))
        for mask in (1, 1 << 63):
            emit(f"masked allocation {mask}", literal(3, width, (), mask=mask))

        # An initializer may only refer to the entry arguments here.
        # Its layout must agree with the first push in the loop.
        row = (0,) * (width - 2) + (1, 2)
        emit("initialized builder", literal(3, width, row), valid=True)
        for column in (0, width - 2, width - 1):
            changed = list(row)
            changed[column] = 1 if column == 0 else 0
            emit(f"wrong initial column {column}", literal(3, width, changed))

        # Change entire push records, preserving alignment and the loop tail.
        emit = fixture(name, write(result, ids, array=owner))
        for bad in (ids[:2], (*ids, 0)):
            emit(f"push width {len(bad)}", write(result, bad, array=owner))
        emit("stale pre-loop owner", write(result, ids, array=3))
        emit("heap field", write(result, (*ids[:-1], owner), array=owner))
        for column in range(3):
            shape = [0, 0, 0]
            shape[column] = 1 << (width - 1)
            emit(f"mask {column}", write(result, ids, array=owner, shape=shape))

        phi = struct.pack("<BB6I", 7, 3, owner, 2, 0, 3, 2, result)
        emit = fixture(name, phi)
        for stale in (3, owner):
            emit(f"stale loop input v{stale}", phi[:-4] + struct.pack("<I", stale))

        emit = fixture(name, struct.pack("<BBIBI", 2, 1, owner, 0, 0))
        for stale in (3, result):
            emit(f"wrong return v{stale}", struct.pack("<BBIBI", 2, 1, stale, 0, 0))

    # The second push must consume the first result and repeat its column
    # types, even when the replacement operands are all defined scalars.
    first = write(12, (6, 1, 2), array=23)
    second = (0, 15, 17)
    emit = fixture("build_twice", first + write(18, second, array=12))
    emit("reuse loop owner", first + write(18, second, array=23))
    emit("change row width", first + write(18, (*second, 0), array=12))
    for pos, value in enumerate((1, 2, 0)):
        changed = list(second)
        changed[pos] = value
        emit(f"mixed column {pos}", first + write(18, changed, array=12))

    # The bypass path returns another empty vector of the same layout.
    # Neither a different allocation width nor reserving the input is valid.
    emit = fixture("collect3", literal(4, 3, ()))
    for width in (2, 4, 16):
        emit(f"alternate allocation width {width}", literal(4, width, ()))
    reserve = struct.pack("<BIBIBIII", 28, 10, 0, 113, 0, 2, 8, 7)
    emit = fixture("collect3", reserve)
    emit("reserve input", reserve[:-8] + struct.pack("<II", 0, 7))
    emit("reserve unrelated length", reserve[:-4] + struct.pack("<I", 1))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_builder.ccoil", Path(tmp))
