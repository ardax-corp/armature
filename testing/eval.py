"""Check source mapping and control-flow-dependent borrows in Coil's Expr evaluator."""
from pathlib import Path
import struct
import subprocess
import sys


def check_sites(source, work):
    rows = [list(map(int, row.split())) for row in
            (work / "x86_64-normal.sites").read_text().splitlines()]
    values = [3, 4, 5, 8, 13, 21, 25, 32, 33, 38, 46, 51]
    assert [row[:3] for row in rows] == [[i, 0, v] for i, v in enumerate(values)], rows
    start = source.index(b"return match e")
    match = source[start:source.index(b"};", start) + 1]
    assert [source[row[4]:row[5]].strip() for row in rows] == [match] * 4 + [
        b"eval(c, x, y)", b"eval(t, x, y)", b"eval(f, x, y)",
        b"eval(l, x, y)", b"eval(r, x, y)", b"a + b", b"a - b", b"a * b"]


def check_edges(emitter, work):
    data = (work / "example.cnmir").read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"

    def emit(body):
        path = work / "variant.cnmir"
        path.write_bytes(body)
        return subprocess.run([emitter, "x86_64", "eval", path, "--coil-unwind", "report_panic"],
                              capture_output=True)

    def call(dst, child):
        return struct.pack("<BIB6I", 8, dst, 0, 0, label, 3, child, 1, 2)

    # Read the toolkit-specific call label after the last If binding.
    last = struct.pack("<B3I", 18, 10, 0, 2)
    label, = struct.unpack_from("<I", data, data.index(last) + len(last) + 10)
    # A Bin child is unavailable on the miss edge leading to If, and
    # the If bindings cannot be used on the matching Bin edge either.
    for dst, child, other in [(21, 9, 6), (32, 6, 9)]:
        original = call(dst, child)
        assert data.count(original) == 1
        run = emit(data.replace(original, call(dst, other)))
        assert run.returncode and not run.stdout and b"does not dominate" in run.stderr, run

    # Move the then block before the block that binds its argument.
    # Archive order changes, control flow and dominance stay the same.
    bind = data.index(struct.pack("<IIB3I", 3, 8, 18, 8, 0, 0))
    then = data.index(struct.pack("<II", 4, 1) + call(21, 9))
    otherwise = data.index(struct.pack("<II", 5, 1) + call(25, 10))
    assert bind < then < otherwise
    run = emit(data[:bind] + data[then:otherwise] + data[bind:then] + data[otherwise:])
    assert not run.returncode and run.stdout.startswith(b"\x7fELF"), run.stderr


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_edges(sys.argv[2], directory)
