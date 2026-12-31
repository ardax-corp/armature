"""Check guarded child borrows and transfers in the split tree entries."""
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

    constructor = [row for row in rows if row[1] == 3]
    assert [row[2] for row in constructor] == [8, 11, 7], constructor
    assert [source[row[4]:row[5]].strip() for row in constructor] == [
        b"bottom_up(depth - 1)", b"bottom_up(depth - 1)", b"depth - 1"]
    assert constructor[0][4] < constructor[1][4]


def reader_mutations(body):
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


def constructor_mutations(body):
    # The returned tuple is two optional references followed by a raw tag.
    signature = struct.Struct("<IIBBIBB")
    original = signature.pack(1, 0, 8, 8, 1, 0, 1)
    for types in [(0, 8, 0), (8, 3, 0), (8, 8, 8)]:
        yield original, signature.pack(1, 0, types[0], types[1], 1, types[2], 1)

    # The saved left child must remain available if the right call fails.
    home = struct.Struct("<BIII")
    yield home.pack(34, 21, 0, 20), home.pack(34, 21, 1, 20)
    yield home.pack(34, 21, 0, 20), home.pack(34, 21, 0, 7)
    save = home.pack(34, 21, 0, 20)
    label, = struct.unpack_from("<I", body, body.index(save) + len(save) + 10)
    call = struct.Struct("<BIB4I")
    yield call.pack(8, 11, 0, 0, label, 1, 7), call.pack(8, 11, 0, 0, label + 1, 1, 7)
    load = struct.Struct("<BII")
    yield load.pack(33, 2, 0), load.pack(33, 2, 1)
    cast = struct.Struct("<BBBII")
    yield cast.pack(6, 2, 0, 20, 8), cast.pack(6, 2, 0, 20, 11)
    for dst, src in ((14, 8), (15, 11)):
        old = cast.pack(6, 2, 8, dst, src)
        yield old, cast.pack(6, 2, 0, dst, src)
        yield old, cast.pack(6, 2, 8, dst, 7)
    yield cast.pack(6, 2, 8, 15, 11), cast.pack(6, 2, 8, 15, 8)

    # Each active child transfers exactly once. A leaf must instead
    # zero both inactive words and its tag.
    result = struct.Struct("<BBIBIII")
    for right in (14, 11, 16):
        yield result.pack(2, 1, 14, 1, 15, 1, 16), result.pack(2, 1, 14, 1, right, 1, 16)
    constant = struct.Struct("<BQI")
    yield constant.pack(0, 1, 16), constant.pack(0, 0, 16)
    for dst in (17, 18, 19):
        yield constant.pack(0, 0, dst), constant.pack(0, 1, dst)


def check_guard(emitter, work):
    path = work / "example.cnmir"
    data = path.read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"
    command = [emitter, "x86_64", "bottom_up,item_check,item_check$words,bottom_up$words"]
    options = ["--coil-unwind", "report_panic"]
    run = subprocess.run([*command, path, *options], capture_output=True)
    assert run.returncode > 0 and not run.stdout, run
    reader = data.index(b"item_check$words")
    constructor = data.index(b"bottom_up$words")
    bad = work / "invalid.cnmir"
    for start, end, mutations in ((reader, constructor, reader_mutations),
                                  (constructor, len(data), constructor_mutations)):
        body = data[start:end]
        for old, new in mutations(body):
            assert body.count(old) == 1, old
            bad.write_bytes(data[:start] + body.replace(old, new) + data[end:])
            run = subprocess.run([*command, bad, *options, "--defer", "queue_cleanup"],
                                 capture_output=True)
            assert run.returncode > 0 and not run.stdout, (old, new, run)


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_guard(sys.argv[2], directory)
