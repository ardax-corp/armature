"""Reject ownership and placement errors in format 35 nested region instances."""
from pathlib import Path
import struct
import subprocess
import sys


def replace(body, old, new):
    assert body.count(old) == 1, old
    return body.replace(old, new)


def mutations(body):
    # v1 and v4 are the two children. v7 holds a copy of each and a
    # transfer of v1, leaving one local owner of v4 to release.
    alloc = struct.Struct("<BIB4I").pack
    rc = struct.Struct("<BIIB").pack
    store = struct.Struct("<B4I").pack
    retain = rc(52, 14, 4, 0)
    release = rc(53, 16, 4, 0)
    first = store(13, 9, 7, 1, 0)
    move = store(62, 12, 7, 1, 3)

    # Keep the instruction count consistent when dropping a count operation.
    start = alloc(16, 1, 3, 1, 1, 0, 1)
    shorter = replace(body, struct.pack("<I", 13) + start, struct.pack("<I", 12) + start)
    yield "missing retain", replace(shorter, retain, b"")
    yield "missing release", replace(shorter, release, b"")
    yield "wrong retain", replace(body, retain, rc(52, 14, 1, 0))
    yield "release moved child", replace(body, release, rc(53, 16, 1, 0))
    yield "release parent", replace(body, release, rc(53, 16, 7, 0))
    yield "release unshared child", replace(body, store(13, 11, 7, 4, 2), store(13, 11, 7, 1, 2))
    yield "copy without releasing owner", replace(body, move, store(13, 12, 7, 1, 3))
    early = replace(body, first, store(62, 9, 7, 1, 0))
    yield "double transfer", early
    yield "copy after transfer", replace(early, move, store(13, 12, 7, 1, 3))
    yield "self reference", replace(body, first, store(13, 9, 7, 7, 0))
    yield "scalar child", replace(body, first, store(13, 9, 7, 0, 0))
    yield "store into child", replace(body, first, store(13, 9, 4, 1, 0))
    yield "wrong tracing bits", replace(body, alloc(16, 7, 3, 2, 4, 0, 166),
                                        alloc(16, 7, 3, 2, 4, 0, 165))

    # Anchor region_allocs to the following steady_calls and bound_words.
    def placement(*ids):
        return struct.pack(f"<{1 + len(ids)}I", len(ids), *ids) + struct.pack("<3I", 0, 4, 1)

    for ids in ((1, 4), (4, 7), (1, 3, 7), (1, 1, 7), (1, 4, 7, 9)):
        yield f"placement {ids}", replace(body, placement(1, 4, 7), placement(*ids))


def check(emitter, work):
    archive = work / "nested.cnmir"
    data = archive.read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"
    start = data.index(b"hold_local$region")
    end = data.index(b"held_value", start) - 4

    def emit(path):
        return subprocess.run([emitter, "x86_64", "hold_local$region,held_value", path,
                               "--coil-unwind", "product_bail", "--defer", "queue_cleanup"],
                              capture_output=True)

    original = emit(archive)
    assert not original.returncode and original.stdout.startswith(b"\x7fELF"), original.stderr
    bad = work / "bad-nested.cnmir"
    for label, forged in mutations(data[start:end]):
        bad.write_bytes(data[:start] + forged + data[end:])
        run = emit(bad)
        assert run.returncode > 0 and not run.stdout, (label, run.stderr)


if __name__ == "__main__":
    check(sys.argv[1], Path(sys.argv[2]))
