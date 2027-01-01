"""Exercise all sixteen temporary owners of a full-width tuple."""
from pathlib import Path
import struct
import sys
import tempfile

from wide_lanes import mutation_fixture
from wide_managed import body, drop, keep
from wide_strings import home, string_keep, word, zero
from wide_writes import write


def check(emitter, archive, work):
    shares = tuple(range(27, 43))
    prefix = []
    for i, value in enumerate(shares):
        alias = 43 + 3 * i
        prefix.extend([keep(alias + 2, 3), string_keep(value, 3),
                       word(alias, value), home(alias + 1, i + 1, alias)])
    row = [struct.pack("<B3I", 58, 6, 0, 1), struct.pack("<BII", 15, 7, 6),
           keep(91, 6), word(92, 6), home(93, 0, 92)]
    store = write(25, shares, 6, 2, (0xffff, 0, 0))
    release = []
    for slot, value in enumerate((6, *shares)):
        empty = 111 + 2 * slot
        release.extend([zero(empty), home(empty + 1, slot, empty), drop(94 + slot, value)])
    end = zero(26)
    record = body(26, *prefix, *row, store, *release, end)
    emit = mutation_fixture(emitter, archive, work, "fill", record,
                            "--defer", "queue_cleanup")
    emit("extra keep", body(26, *prefix, *prefix[-4:], *row, store, *release, end))
    emit("missing last drop", body(26, *prefix, *row, store, *release[:-3], end))
    for i in range(16):
        # Preserve the full reference mask while losing one required owner.
        fields = list(shares)
        fields[i] = shares[(i + 1) % 16]
        changed = write(25, fields, 6, 2, (0xffff, 0, 0))
        emit(f"unused share {i}", body(26, *prefix, *row, changed, *release, end))


if __name__ == "__main__":
    directory = Path(sys.argv[2])
    with tempfile.TemporaryDirectory(dir=directory) as tmp:
        check(sys.argv[1], directory / "wide_full.ccoil", Path(tmp))
