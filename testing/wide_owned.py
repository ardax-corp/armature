"""Check the allocation, borrowed references and live owner of a tuple builder."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_alloc import literal
from wide_lanes import mutation_fixture
from wide_writes import write


def push(result, owner, fields, mask):
    return write(result, fields, array=owner, shape=(mask, 0, 0))


def check(emitter, archive, work):
    def fixture(name, record):
        directory = Path(tempfile.mkdtemp(dir=work))
        return mutation_fixture(emitter, archive, directory, name, record,
                                "--defer", "queue_cleanup")

    # Even an empty result carries the reference layout for later appends.
    emit = fixture("empty_text", literal(0, 3, (), mask=2))
    for width in (3, 4, 16):
        emit(f"last field {width}", literal(0, width, (), mask=1 << (width - 1)), valid=True)
        emit(f"outside row {width}", literal(0, width, (), mask=1 << width))
    for width in (2, 17):
        emit(f"unsupported width {width}", literal(0, width, (), mask=1))
    for bit in (32, 63):
        emit(f"high allocation bit {bit}", literal(0, 3, (), mask=1 << bit))

    # Check each field in both rows. The vector gains one owner per
    # occurrence, even when the same borrowed argument fills all slots.
    values = (0, 2, 1, 1, 2, 0)
    emit = fixture("make_objects", literal(3, 3, values, mask=5))
    emit("repeated object", literal(3, 3, (0, 2, 0) * 2, mask=5), valid=True)
    for mask in (0, 1, 4, 7, 13, (1 << 63) | 5):
        emit(f"literal mask {mask}", literal(3, 3, values, mask=mask))
    for column in range(len(values)):
        for source in ((0,) if column % 3 == 1 else (2, 3, 4)):
            changed = list(values)
            changed[column] = source
            emit(f"literal word {column} from v{source}", literal(3, 3, changed, mask=5))
    emit("partial row", literal(3, 3, values[:-1], mask=5))

    for name, owner, result, fields, mask in (
        ("build_text", 16, 11, (5, 1, 10), 2),
        ("build16", 15, 10, (1, *([5] * 14), 1), 0x8001),
    ):
        width = len(fields)
        emit = fixture(name, literal(2, width, (), mask=mask))
        for wrong in (0, mask ^ 1, mask | (1 << width), mask | (1 << 63)):
            emit(f"allocation mask {wrong}", literal(2, width, (), mask=wrong))
        emit("different allocation width", literal(2, width + 1, (), mask=mask))

        emit = fixture(name, push(result, owner, fields, mask))
        for wrong in (0, mask ^ 1, mask | (1 << width), mask | (1 << 63)):
            emit(f"push mask {wrong}", push(result, owner, fields, wrong))
        for shape in ((mask, 1, 0), (mask, 0, 1)):
            emit(f"nested shape {shape}", write(result, fields, array=owner, shape=shape))
        for stale in (1, 2, result):
            emit(f"append to v{stale}", push(result, stale, fields, mask))
        for column in range(width):
            if mask & (1 << column):
                for source in (0, 2, owner, result):
                    changed = list(fields)
                    changed[column] = source
                    emit(f"reference {column} from v{source}", push(result, owner, changed, mask))

        # Moving a reference changes the physical layout even if the push
        # and its operands agree. The allocation still uses the old mask.
        changed = list(fields)
        changed[0], changed[1] = changed[1], changed[0]
        emit("shifted reference", push(result, owner, changed, mask ^ 3))
        emit("different row width", push(result, owner, (*fields, 0), mask))
        phi = struct.pack("<BB6I", 7, 3, owner, 2, 0, 2, 2, result)
        emit = fixture(name, phi)
        for stale in (1, 2, owner):
            emit(f"backedge v{stale}", phi[:-4] + struct.pack("<I", stale))
        emit = fixture(name, struct.pack("<BBIBI", 2, 1, owner, 0, 0))
        for stale in (1, 2, result):
            emit(f"return v{stale}", struct.pack("<BBIBI", 2, 1, stale, 0, 0))

    # v12 replaces v19 after the first push. v1 and v2 are borrowed
    # parameters and can be repeated, but neither can replace the owner.
    first = push(12, 19, (1, 6, 2), 5)
    second = push(14, 12, (2, 6, 2), 5)
    emit = fixture("build_alias", first + second)
    emit("reuse first argument", first + push(14, 12, (1, 6, 1), 5), valid=True)
    for source in (1, 2, 3, 19):
        emit(f"second owner v{source}", first + push(14, source, (2, 6, 2), 5))
    for source in (3, 12, 19):
        emit(f"builder as payload v{source}", first + push(14, 12, (2, 6, source), 5))
    emit("boolean replaces integer", first + push(14, 12, (2, 7, 2), 5))
    emit("first mask mismatch", push(12, 19, (1, 6, 2), 1) + second)
    emit("second mask mismatch", first + push(14, 12, (2, 6, 2), 1))
    emit("different second layout", first + push(14, 12, (2, 6, 6), 1))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_owned.ccoil", Path(tmp))
