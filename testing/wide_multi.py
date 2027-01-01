"""Check independent string owners, including two keeps of one input."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import mutation_fixture
from wide_managed import bad_shapes, body, drop, keep
from wide_nested import index
from wide_strings import home, string_keep, word, zero
from wide_writes import write


def check(emitter, archive, work):
    for name, row, result, first, token, other in (
        ("set_pair", 7, 13, 15, 23, 4),
        ("set_twice", 15, 16, 18, 28, 3),
    ):
        second = first + 1
        inputs = (3, other)
        prefix = []
        for i, source in enumerate(inputs):
            alias = first + 2 + 3 * i
            prefix.extend([keep(alias + 2, source), string_keep(first + i, source),
                           word(alias, first + i), home(alias + 1, i + 1, alias)])
        if name == "set_pair":
            detach = [struct.pack("<B3I", 58, row, 0, 1), struct.pack("<BII", 15, 8, row)]
        else:
            detach = [struct.pack("<BIIBI", 14, 6, 0, 1, 0), struct.pack("<BII", 15, 7, 6),
                      struct.pack("<B3I", 11, 8, 0, 0), struct.pack("<B3I", 58, 9, 8, 1),
                      struct.pack("<BII", 15, 10, 9), struct.pack("<B3I", 11, 14, 0, 0),
                      index(row, 14, 1)]
        acquire = [keep(token, row), word(token + 1, row), home(token + 2, 0, token + 1)]
        fields = (first, 1, second)
        store = write(result, fields, row, 2, (5, 0, 0))
        owners = (row, first, second)
        release = []
        for slot, value in enumerate(owners):
            empty = token + 6 + 2 * slot
            release.extend([zero(empty), home(empty + 1, slot, empty), drop(token + 3 + slot, value)])
        ops = prefix + detach + acquire + [store] + release + [zero(result + 1)]
        emit = mutation_fixture(emitter, archive, work, name, body(result + 1, *ops),
                                "--defer", "queue_cleanup")

        def change(label, start, length, *new, valid=False):
            at = ops.index(start)
            emit(label, body(result + 1, *ops[:at], *new, *ops[at + length:]), valid=valid)

        for op in (*prefix, *acquire, *release):
            change(f"omit instruction {ops.index(op)}", op, 1)
        for i, source in enumerate(inputs):
            alias = first + 2 + 3 * i
            inc, call, cast, save = prefix[4 * i:4 * i + 4]
            for wrong in (0, first):
                change(f"keep v{wrong} as string {i}", inc, 2,
                       keep(alias + 2, wrong), string_keep(first + i, wrong))
            change(f"retain wrong input {i}", inc, 1, keep(alias + 2, 0))
            change(f"wrong helper {i}", call, 1, string_keep(first + i, source, 246))
            change(f"save stale input {i}", cast, 1, word(alias, source))
            change(f"save other result {i}", cast, 1, word(alias, second - i))
            for slot in (0, 2 - i):
                change(f"save string {i} in slot {slot}", save, 1, home(alias + 1, slot, alias))
            # A matching shape cannot make a borrowed argument or another
            # keep result a substitute for an independent temporary.
            for wrong in (0, *sorted(set(inputs)), row, second - i):
                values = list(fields)
                values[2 * i] = wrong
                change(f"use v{wrong} in column {2 * i}", store, 1,
                       write(result, values, row, 2, (5, 0, 0)))
        change("overwrite first share", prefix[5], 2,
               string_keep(first, other), word(first + 5, first))
        for slot, owner in enumerate(owners):
            empty = token + 6 + 2 * slot
            clear, dec = release[3 * slot + 1:3 * slot + 3]
            for wrong in range(3):
                if wrong != slot:
                    change(f"clear slot {wrong} for v{owner}", clear, 1, home(empty + 1, wrong, empty))
            for wrong in (0, *sorted(set(inputs)), *owners):
                if wrong != owner:
                    change(f"drop v{wrong} for slot {slot}", dec, 1, drop(token + 3 + slot, wrong))
        change("release second string before first", release[3], 6, *release[6:], *release[3:6])
        for mask in bad_shapes(5):
            change(f"wrong mask {mask}", store, 1, write(result, fields, row, 2, mask))
        # Repeated fields acquire more vector references, with no extra
        # cleanup slots. Include the last representable reference bit.
        for values, mask in (((first, second, first), 7),
                             ((1,) * 14 + (first, second), 0xc000)):
            change(f"valid mask {mask}", store, 1,
                   write(result, values, row, 2, (mask, 0, 0)), valid=True)


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_multi.ccoil", Path(tmp))
