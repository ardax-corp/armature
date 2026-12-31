"""Check mixed scalar/reference payloads and cleanup homes in the Expr builder."""
from pathlib import Path
import struct
import subprocess
import sys


def check_sites(source, work):
    rows = [list(map(int, row.split())) for row in
            (work / "x86_64-normal.sites").read_text().splitlines()]
    assert [r[0] for r in rows] == list(range(len(rows))), rows
    spans = {(r[1], r[2]): source[r[4]:r[5]].strip() for r in rows}
    assert len(spans) == len(rows)
    # Both constructors make overlapping calls. Distinguish their
    # identical first and second child expressions by source position.
    offsets = {(r[1], r[2]): r[4] for r in rows}
    for variant, dst, children in [(b"Bin", 61, (55, 60)), (b"If", 45, (34, 39, 44))]:
        assert spans[0, dst].startswith(b"return Expr::" + variant + b"(")
        for i, child in enumerate(children, 1):
            assert spans[0, child] == b"build(depth - 1, s + %d)" % i
            assert 0 < offsets[0, child] - offsets[0, dst] < len(spans[0, dst])
    assert spans[0, 21] == b"seed * 48271"
    assert spans[0, 30] == spans[0, 52] == b"depth - 1"
    for dst, arg in zip((13, 21, 25, 32, 33), b"ctflr"):
        assert spans[1, dst] == b"eval(%c, x, y)" % arg
    assert spans[1, 38] == b"a + b" and spans[1, 46] == b"a - b" and spans[1, 51] == b"a * b"


def mutations(data):
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"

    def home(token, slot, value):
        return struct.pack("<B3I", 34, token, slot, value)

    # The If arm has two simultaneously live children. Bin uses a
    # separate home at index two, even though it has only two children.
    yield home(73, 1, 72), home(73, 0, 72), b"duplicate MIR enum home"
    for token, slot, value in [(79, 2, 78), (81, 0, 80), (83, 1, 82)]:
        yield home(token, slot, value), home(token, int(slot == 0), value), b"unexpected MIR cleanup word"

    def binary(mask=6, left=55, right=60, layout=41):
        return struct.pack("<BIBIB6I", 57, mask, 0, 61, 2, 2, 3, 49, left, right, layout)

    def branch(mask=7, cond=34, yes=39, no=44, layout=42):
        return struct.pack("<BIBIB6I", 57, mask, 0, 45, 2, 3, 3, cond, yes, no, layout)

    # Marking the operator as an owner is as invalid as dropping a child.
    for mask in (7, 4, 2, 14):
        yield binary(), binary(mask=mask), b"invalid MIR enum owner mask"
    yield branch(), branch(mask=3), b"invalid MIR enum owner mask"
    yield binary(), binary(layout=42), b"invalid MIR owned enum layout"
    yield branch(), branch(layout=41), b"invalid MIR owned enum layout"
    yield binary(), binary(left=60, right=55), b"invalid MIR owned enum child"
    yield branch(), branch(no=39), b"invalid MIR owned enum child"

    # Derive the call label from this archive since toolkit IDs vary.
    prefix = struct.pack("<BIBI", 8, 60, 0, 0)
    assert data.count(prefix) == 1
    label, = struct.unpack_from("<I", data, data.index(prefix) + len(prefix))
    yield (prefix + struct.pack("<I", label), prefix + struct.pack("<I", label + 1),
           b"expected recursive MIR child call")


def check_ownership(emitter, work):
    original = work / "example.cnmir"
    command = [emitter, "x86_64", "build,eval"]
    options = ["--coil-unwind", "report_panic"]
    run = subprocess.run([*command, original, *options], capture_output=True)
    assert run.returncode and not run.stdout, run
    data = original.read_bytes()
    bad = work / "invalid.cnmir"
    for old, new, diagnostic in mutations(data):
        assert data.count(old) == 1, old
        bad.write_bytes(data.replace(old, new))
        run = subprocess.run([*command, bad, *options, "--defer", "queue_cleanup"],
                             capture_output=True)
        assert run.returncode and not run.stdout and diagnostic in run.stderr, (new, run)

    # Force checked addition to overflow after one or two successful children.
    for case, arg, dst in [(1, 2, 58), (2, 2, 37), (3, 3, 42)]:
        old = struct.pack("<BqI", 0, arg, dst)
        assert data.count(old) == 1
        path = work / f"overflow-{case}.cnmir"
        path.write_bytes(data.replace(old, struct.pack("<BqI", 0, (1 << 63) - 1, dst)))


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_ownership(sys.argv[2], directory)
