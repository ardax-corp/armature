"""Check source sites and ownership evidence in the recursive tree example."""
from pathlib import Path
import struct
import subprocess
import sys


def check_sites(source, work):
    rows = [list(map(int, row.split())) for row in
            (work / "x86_64-normal.sites").read_text().splitlines()]
    # Each child has its own call site even though the source text is identical.
    start = source.index(b"return match t")
    match = source[start:source.index(b"};", start) + 1]
    build = b"bottom_up(depth - 1)"
    constructor = b"return Tree::Node(bottom_up(depth - 1), bottom_up(depth - 1))"
    spans = [source[r[4]:r[5]].strip() for r in rows]
    assert spans == [build, build, constructor, b"return Tree::Leaf()", b"depth - 1",
                     b"", match, b"item_check(left)", b"item_check(right)",
                     b"1 + item_check(left)", b"1 + item_check(left) + item_check(right)"], spans
    assert rows[0][4] < rows[1][4]
    assert [r[:3] for r in rows] == [[i, int(i >= 5), v] for i, v in
                                      enumerate([8, 11, 12, 3, 7, 0, 1, 3, 6, 5, 7])], rows


def mutations(data):
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"
    cleanup = b"unexpected MIR cleanup word"
    # The first owner is saved across the second call. Save, clear,
    # and unwind must all refer to the same slot.
    for token, value in [(15, 14), (20, 19)]:
        yield struct.pack("<B3I", 34, token, 0, value), struct.pack("<B3I", 34, token, 1, value), cleanup
    yield struct.pack("<B2I", 33, 2, 0), struct.pack("<B2I", 33, 2, 1), cleanup
    yield struct.pack("<BIIB", 52, 16, 12, 0), struct.pack("<BIIB", 52, 16, 8, 0), cleanup

    # Resolve the current recursive label without hard-coding the toolchain's ID.
    save = struct.pack("<B3I", 34, 15, 0, 14)
    label, = struct.unpack_from("<I", data, data.index(save) + len(save) + 10)
    call = struct.Struct("<BIB4I")
    yield (call.pack(8, 11, 0, 0, label, 1, 7), call.pack(8, 11, 0, 0, label + 1, 1, 7),
           b"expected recursive MIR child call")

    def node(mask=3, left=8, right=11, kinds=10):
        return struct.pack("<BIBIB5I", 57, mask, 0, 12, 2, 1, 2, left, right, kinds)

    # A reuse slot needs a different runtime contract. Inserting a
    # value after the slot flag must not silently turn it into a copy.
    yield node(), node()[:5] + struct.pack("<BI", 1, 8) + node()[6:], b"unexpected MIR tag"
    for mask in (0, 1, 7):
        yield node(), node(mask=mask), b"invalid MIR enum owner mask"
    for forged in (node(right=8), node(left=11), node(kinds=0), node(kinds=9)):
        yield node(), forged, b"invalid MIR owned enum"


def check_ownership(emitter, work):
    data = (work / "example.cnmir").read_bytes()
    # Without a cleanup queue, failure in the right subtree would
    # strand the completed left owner.
    run = subprocess.run([emitter, "x86_64", "bottom_up,item_check", work / "example.cnmir",
                          "--coil-unwind", "report_panic"], capture_output=True)
    assert run.returncode and not run.stdout, run
    bad = work / "invalid.cnmir"
    for original, forged, diagnostic in mutations(data):
        assert data.count(original) == 1, original
        bad.write_bytes(data.replace(original, forged))
        run = subprocess.run([emitter, "x86_64", "bottom_up,item_check", bad,
                              "--coil-unwind", "report_panic", "--defer", "queue_cleanup"],
                             capture_output=True)
        assert run.returncode and not run.stdout and diagnostic in run.stderr, (forged, run)


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_ownership(sys.argv[2], directory)
