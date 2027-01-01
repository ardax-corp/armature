"""Reject inconsistent allocation metadata and calls across tree region clones."""
from pathlib import Path
import struct
import subprocess
import sys

from tree_words import check_sites


BOX = b"bottom_up$region"
WORDS = BOX + b"$words"
SELECTION = "bottom_up$region,item_check,item_check$words,bottom_up$region$words"


def name(value):
    return struct.pack("<I", len(value)) + value


def label(data, position, symbol):
    assert data.startswith(name(symbol), position)
    return struct.unpack_from("<I", data, position + len(name(symbol)) + 4)[0]


def replace(body, old, new):
    assert body.count(old) == 1, old
    return body.replace(old, new)


def mutations(body, symbol):
    # Only the boxed clone keeps its unsuffixed internal name. The pad
    # follows that internal name, not necessarily the exported symbol.
    inner = b"bottom_up" if symbol == BOX else WORDS
    wrong = BOX if symbol == BOX else b"bottom_up$words"
    offset = len(name(symbol)) + 8
    assert body.startswith(name(inner), offset)
    yield body[:offset] + name(wrong) + body[offset + len(name(inner)):]
    yield replace(body, name(inner + b"$pad"), name(wrong + b"$pad"))

    # Both clones retain the boxed allocation IDs, even though the split
    # entry returns two child words and a tag without allocating a root.
    def regions(*ids):
        return struct.pack("<I", len(ids)) + b"".join(struct.pack("<I", i) for i in ids)

    # Anchor the set to the succeeding steady_calls and bound_words tables.
    tail = struct.pack("<5I", 2, 8, 11, 1, 0)
    for ids in [(), (3,), (12,), (3, 3), (3, 8), (3, 11, 12)]:
        yield replace(body, regions(3, 12) + tail, regions(*ids) + tail)


def check_regions(emitter, work):
    path = work / "example.cnmir"
    data = path.read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"

    def emit(selection, archive, defer=True):
        args = [emitter, "x86_64", selection, archive, "--coil-unwind", "report_panic"]
        if defer:
            args += ["--defer", "queue_cleanup"]
        return subprocess.run(args, capture_output=True)

    def reject(archive, selection=SELECTION):
        bad = work / "invalid.cnmir"
        bad.write_bytes(archive)
        run = emit(selection, bad)
        assert run.returncode > 0 and not run.stdout, run

    run = emit(SELECTION, path, defer=False)
    assert run.returncode > 0 and not run.stdout, run
    boxed = data.index(name(BOX))
    split = data.index(name(WORDS))
    for start, end, symbol in [(boxed, data.index(name(b"item_check")), BOX),
                               (split, len(data), WORDS)]:
        for forged in mutations(data[start:end], symbol):
            reject(data[:start] + forged + data[end:])

    # Include the ordinary boxed function so an unresolved symbol cannot
    # hide a call that would give a region child the wrong lifetime.
    combined = SELECTION + ",bottom_up"
    both = work / "both.cnmir"
    selected = subprocess.check_output(["target/archive-build/debug/armature-select",
                                        work / "example.ccoil", "--select", combined, both],
                                       text=True)
    assert selected.strip() == combined
    run = emit(combined, both)
    assert not run.returncode and run.stdout.startswith(b"\x7fELF"), run.stderr
    group = both.read_bytes()
    call = struct.Struct("<BIB4I")
    boxed = group.index(name(BOX))
    split = group.index(name(WORDS))
    ordinary = group.index(name(b"bottom_up"), split)
    regular = label(group, ordinary, b"bottom_up")
    region = label(group, boxed, BOX)
    assert regular != region
    for start, end in [(boxed, split), (split, ordinary)]:
        for dst in (8, 11):
            forged = replace(group[start:end], call.pack(8, dst, 0, 0, region, 1, 7),
                             call.pack(8, dst, 0, 0, regular, 1, 7))
            reject(group[:start] + forged + group[end:], combined)
    # The reverse substitution would let region storage escape to the heap.
    for dst in (8, 11):
        forged = replace(group[ordinary:], call.pack(8, dst, 0, 0, regular, 1, 7),
                         call.pack(8, dst, 0, 0, region, 1, 7))
        reject(group[:ordinary] + forged, combined)


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_regions(sys.argv[2], directory)
