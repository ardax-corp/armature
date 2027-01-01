"""Check the reference mask and ownership sequence on managed wide lanes."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import lane, mutation_fixture
from wide_writes import write


def bad_shapes(mask):
    # Omitting a reference, treating a scalar as a handle or setting
    # unrelated shape bits can all change what the boxed fallback owns.
    for bit in (1, 2, 4, 8, 1 << 63):
        yield mask ^ bit, 0, 0
    yield mask, 2, 0
    yield mask, 0, 1


def keep(token, source):
    return struct.pack("<BIIB", 52, token, source, 0)


def drop(token, source):
    return struct.pack("<BIIB", 53, token, source, 0)


def body(result, *instructions):
    return (struct.pack("<I", len(instructions)) + b"".join(instructions)
            + struct.pack("<BBI", 2, 1, result))


def reads(emitter, archive, work):
    # v3 is the only managed projection. text_at transfers its retain
    # to the caller, whereas number_at drops it before returning v2.
    read = lane((2, 3, 4), shape=(2, 0, 0))
    for name, result, tail in (("text_at", 3, ()), ("number_at", 2, (drop(9, 3),))):
        ops = (keep(8, 3), *tail)
        record = body(result, read, *ops)
        emit = mutation_fixture(emitter, archive, work, name, record)
        emit("reserved RC hook", record, hook="coil_native_rc")
        for fields, mask in (((3, 2, 4), 1), ((2, 4, 3), 4)):
            moved = lane(fields, shape=(mask, 0, 0))
            emit(f"moved reference {mask}", body(result, moved, *ops), valid=True)
        for shape in bad_shapes(2):
            emit(f"wrong read shape {shape}", body(result, lane((2, 3, 4), shape=shape), *ops))
        for other in (0, 2, 5):
            emit(f"retain v{other}", body(result, read, keep(8, other), *tail))
        emit("missing retain", body(result, read, *tail))
        emit("release instead of retain", body(result, read, drop(8, 3), *tail))
        emit("retain token aliases bool", body(result, read, keep(4, 3), *tail))
        emit("redefine array", body(result, lane((2, 0, 4), shape=(2, 0, 0)), *ops))
        if name == "text_at":
            emit("return parent instead of field", body(0, read, *ops))
            emit("return unretained sibling", body(5, read, *ops))
        else:
            emit("leak retained field", body(result, read, keep(8, 3)))
            emit("release parent", body(result, read, keep(8, 3), drop(9, 0)))
            emit("duplicate RC token", body(result, read, keep(8, 3), drop(8, 3)))
            emit("release token aliases bool", body(result, read, keep(8, 3), drop(4, 3)))
            emit("release before retain", body(result, read, drop(9, 3), keep(8, 3)))


def two_references(emitter, archive, work):
    # The mask describes both references, including a field the compiler
    # leaves borrowed. An outstanding retain must name the returned field.
    read = lane((2, 3, 4), shape=(5, 0, 0))
    first = keep(8, 2)
    last = keep(9, 4)
    release = drop(10, 4)
    record = body(2, read, first, last, release)
    emit = mutation_fixture(emitter, archive, work, "first_of_two", record)
    emit("leak second retain", body(2, read, first, last))
    emit("return dropped second field", body(4, read, first, last, release))
    emit("release returned field", body(2, read, first, last, drop(10, 2)))
    emit("release unretained second field", body(2, read, first, release))
    emit("retain first twice and drop second", body(2, read, first, keep(9, 2), release))
    emit("duplicate retain token", body(2, read, first, keep(8, 4), release))

    record = body(4, read, keep(10, 4))
    emit = mutation_fixture(emitter, archive, work, "last_of_two", record)
    emit("transfer borrowed first field", body(2, read, keep(10, 4)))
    emit("retain different field", body(4, read, keep(10, 2)))
    emit("mask omits borrowed field", body(4, lane((2, 3, 4), shape=(4, 0, 0)), keep(10, 4)))

    record = body(3, read, keep(10, 4), drop(11, 4))
    emit = mutation_fixture(emitter, archive, work, "value_of_two", record)
    emit("release borrowed first field", body(3, read, keep(10, 4), drop(11, 2)))
    emit("retain one field and drop both", body(3, read, last, release, drop(11, 2)))
    emit("leak first on scalar return", body(3, read, first, last, release))
    emit("release second twice", body(3, read, first, last, release, drop(11, 4)))


def writes(emitter, archive, work):
    for name, dst, fields, index, mask in (
        ("append_text", 4, (2, 1, 3), None, 2),
        ("replace_text", 4, (1, 2, 3), 1, 2),
        ("append_alias", 3, (1, 2, 1), None, 5),
    ):
        shape = (mask, 0, 0)
        record = write(dst, fields, index=index, shape=shape)
        emit = mutation_fixture(emitter, archive, work, name, record)
        for bad in bad_shapes(mask):
            emit(f"wrong write shape {bad}", write(dst, fields, index=index, shape=bad))
        payload = fields[0] if mask == 5 else fields[1]
        emit("payload as parent", write(dst, fields, array=payload, index=index, shape=shape))
        for pos in range(len(fields)):
            if not mask & (1 << pos):
                continue
            # Both v0 and the borrowed payload are heap parameters. A
            # matching type and mask must not allow storing the row in itself.
            changed = list(fields)
            changed[pos] = 0
            emit(f"self reference at {pos}", write(dst, changed, index=index, shape=shape))
            if index is None:
                changed[pos] = dst
                emit(f"push result as field {pos}", write(dst, changed, shape=shape))

        if name == "append_alias":
            # Extend append_alias to the maximum width. Repeated references each
            # need their own bit, including the last field before the shape words.
            full = (1,) + (2,) * 14 + (1,)
            emit("sixteen words", write(3, full, shape=(0x8001, 0, 0)), valid=True)
            emit("missing last reference", write(3, full, shape=(1, 0, 0)))
            emit("seventeen words", write(3, (*full, 1), shape=(0x18001, 0, 0)))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        archive = directory / "wide_managed.ccoil"
        reads(sys.argv[1], archive, Path(tmp))
        two_references(sys.argv[1], archive, Path(tmp))
        writes(sys.argv[1], archive, Path(tmp))
