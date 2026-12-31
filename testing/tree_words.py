"""Check the tag guard and child casts in the split item_check entry."""
from pathlib import Path
import struct
import subprocess
import sys


def check_sites(source, work):
    rows = [list(map(int, row.split())) for row in
            (work / "x86_64-normal.sites").read_text().splitlines()]
    words = [row for row in rows if row[1] == 2]
    assert [row[2] for row in words] == [3, 6, 5, 7], words
    assert [source[row[4]:row[5]].strip() for row in words] == [
        b"item_check(left)", b"item_check(right)", b"1 + item_check(left)",
        b"1 + item_check(left) + item_check(right)"]


def mutations(body):
    # The first two inputs are possible references, followed by the raw
    # tag. Only the nonzero arm can borrow either input as a heap object.
    cast = struct.Struct("<BBBII")
    for dst, child in [(1, 9), (2, 10)]:
        original = cast.pack(6, 2, 3, dst, child)
        yield original, cast.pack(6, 2, 3, dst, 11)
        yield original, cast.pack(6, 2, 0, dst, child)

    # Even a correctly encoded cast cannot define a raw scalar. Conversely
    # a scalar parameter cannot be interpreted as a possible reference.
    types = bytes([3, 3, 3, 0, 0, 0, 0, 0, 0, 8, 8, 0, 0, 2])
    for index in (1, 2, 9, 10):
        yield types, types[:index] + b"\0" + types[index + 1:]

    constant = struct.Struct("<BQI")
    yield constant.pack(0, 0, 12), constant.pack(0, 1, 12)
    compare = struct.Struct("<BBBIII")
    for wrong in (9, 10, 12):
        yield compare.pack(4, 4, 0, 13, 11, 12), compare.pack(4, 4, 0, 13, wrong, 12)
    branch = struct.Struct("<BIII")
    yield branch.pack(1, 13, 2, 1), branch.pack(1, 13, 1, 2)
    yield branch.pack(1, 13, 2, 1), branch.pack(1, 13, 1, 1)

    # A heapref type alone is insufficient. Neither the old boxed root
    # (v0) nor an unconverted input is a live borrow in the split body.
    prefix = struct.pack("<BIBI", 8, 3, 0, 0)
    assert body.count(prefix) == 1
    label, = struct.unpack_from("<I", body, body.index(prefix) + len(prefix))
    for arg in (0, 9, 11):
        yield (prefix + struct.pack("<3I", label, 1, 1),
               prefix + struct.pack("<3I", label, 1, arg))


def check_guard(emitter, work):
    data = (work / "example.cnmir").read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"
    offset = data.index(b"item_check$words")
    body = data[offset:]
    path = work / "invalid.cnmir"
    for old, new in mutations(body):
        assert body.count(old) == 1, old
        path.write_bytes(data[:offset] + body.replace(old, new))
        run = subprocess.run([emitter, "x86_64", "bottom_up,item_check,item_check$words", path,
                              "--coil-unwind", "report_panic", "--defer", "queue_cleanup"],
                             capture_output=True)
        assert run.returncode > 0 and not run.stdout, (old, new, run)


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_guard(sys.argv[2], directory)
