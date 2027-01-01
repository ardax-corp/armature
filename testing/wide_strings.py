"""Validate the two live owners in a nested string tuple replacement."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import mutation_fixture
from wide_managed import bad_shapes, body, drop, keep
from wide_nested import index
from wide_writes import write


def string_keep(dst, source, helper=245):
    return struct.pack("<BIBIBII", 28, dst, 0, helper, 0, 1, source)


def word(dst, source):
    return struct.pack("<BBBII", 6, 2, 0, dst, source)


def home(dst, slot, value):
    return struct.pack("<B3I", 34, dst, slot, value)


def zero(dst):
    return struct.pack("<BQI", 0, 0, dst)


def check(emitter, archive, work):
    for name, row, result, text, token in (
        ("set_row", 7, 13, 15, 19),
        ("set_field", 16, 17, 19, 25),
    ):
        # v0 owns the outer vector, v3 is borrowed. The string_keep
        # result occupies home 1 before the row is rooted in home 0.
        prefix = [struct.pack("<BQI", 2, 0, 4), keep(text + 3, 3),
                  string_keep(text, 3), word(text + 1, text), home(text + 2, 1, text + 1)]
        if name == "set_row":
            detach = [struct.pack("<B3I", 58, row, 0, 1), struct.pack("<BII", 15, 8, row)]
        else:
            detach = [struct.pack("<BIIBI", 14, 7, 0, 1, 0), struct.pack("<BII", 15, 8, 7),
                      struct.pack("<B3I", 11, 9, 0, 0), struct.pack("<B3I", 58, 10, 9, 1),
                      struct.pack("<BII", 15, 11, 10), struct.pack("<B3I", 11, 15, 0, 0),
                      index(row, 15, 1)]
        acquire = [keep(token, row), word(token + 1, row), home(token + 2, 0, token + 1)]
        fields = (1, text, 4)
        shape = (2, 0, 0)
        store = write(result, fields, row, 2, shape)
        free_row = [zero(token + 5), home(token + 6, 0, token + 5), drop(token + 3, row)]
        free_text = [zero(token + 7), home(token + 8, 1, token + 7), drop(token + 4, text)]
        ops = prefix + detach + acquire + [store] + free_row + free_text + [zero(result + 1)]
        emit = mutation_fixture(emitter, archive, work, name, body(result + 1, *ops),
                                "--defer", "queue_cleanup")

        def reject(label, old, *new):
            i = ops.index(old)
            emit(label, body(result + 1, *ops[:i], *new, *ops[i + 1:]))

        for op in (*prefix[1:], *acquire, *free_row, *free_text):
            reject(f"omit instruction {ops.index(op)}", op)
        reject("different host helper", prefix[2], string_keep(text, 3, 246))
        reject("retain parent", prefix[1], keep(text + 3, 0))
        reject("keep parent", prefix[2], string_keep(text, 0))
        emit("use parent as string source",
             body(result + 1, ops[0], keep(text + 3, 0), string_keep(text, 0), *ops[3:]))
        reject("overwrite argument", prefix[2], string_keep(3, 3))
        reject("home original argument", prefix[3], word(text + 1, 3))
        reject("home text as row", acquire[1], word(token + 1, text))
        reject("row retain targets text", acquire[0], keep(token, text))
        reject("row release targets text", free_row[2], drop(token + 3, text))
        for label, op, dst, slot in (
            ("save text", prefix[4], text + 2, 1),
            ("save row", acquire[2], token + 2, 0),
            ("clear row", free_row[1], token + 6, 0),
            ("clear text", free_text[1], token + 8, 1),
        ):
            reject(label + " wrong slot", op, home(dst, 1 - slot, dst - 1))
            reject(label + " wrong word", op, home(dst, slot, 1))
        for other in (0, 3, row):
            reject(f"drop v{other} as text", free_text[2], drop(token + 4, other))
            reject(f"store v{other} as text", store, write(result, (1, other, 4), row, 2, shape))
        for other in (0, 3, text):
            reject(f"store into v{other}", store, write(result, fields, other, 2, shape))
        # One temporary may populate multiple columns. Shape bits
        # must agree even beyond the two inline operands.
        for values, mask in (((text, 1, 4), 1), ((1, 4, text), 4),
                             ((text,) + (1,) * 14 + (text,), 0x8001)):
            at = ops.index(store)
            moved = write(result, values, row, 2, (mask, 0, 0))
            emit(f"kept string mask {mask}",
                 body(result + 1, *ops[:at], moved, *ops[at + 1:]), valid=True)
        reject("unused temporary", store, write(result, (1, 1, 4), row, 2))
        reject("stale input at end", store, write(result, (1, 4, 3), row, 2, (4, 0, 0)))
        reject("unmarked last column", store, write(result, (1, 4, text), row, 2))
        for invalid in bad_shapes(2):
            reject(f"invalid shape {invalid}", store, write(result, fields, row, 2, invalid))
        if name == "set_field":
            reject("reload another parent", detach[5], struct.pack("<B3I", 11, 15, 3, 0))
            reject("reload stale vector", detach[6], index(row, 9, 1))
            reject("reload another row", detach[6], index(row, 15, 2))
        else:
            reject("detach through text", detach[0], struct.pack("<B3I", 58, row, text, 1))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_strings.ccoil", Path(tmp))
