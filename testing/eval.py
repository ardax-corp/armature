"""Check source mapping and control-flow-dependent borrows in Coil's Expr evaluator."""
from pathlib import Path
import re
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


def check_debug(source, obj, arch):
    # The x86 relocation points at the displacement after the CALL opcode.
    # The other two targets relocate the instruction itself.
    def dump(option):
        return subprocess.check_output(["readelf", option, obj], text=True)

    calls = {int(offset, 16) - (arch == "x86_64") for offset in
             re.findall(r"^([0-9a-f]+)\s+.*\seval [+-]", dump("-Wr"), re.M)}
    lines = {int(pc, 0): int(line) for line, pc in
             re.findall(r"enum_payload_walk\.coil\s+(\d+)\s+(\S+)\s+x", dump("-wL"))}
    expected = {i for i, line in enumerate(source.splitlines(), 1)
                if re.search(rb"eval\([clrtf], x, y\)", line)}
    assert len(calls) == len(expected) == 5
    assert {lines[pc] for pc in calls} == expected, lines
    length, = re.findall(r"FDE .*pc=0+\.\.([0-9a-f]+)", dump("-wf"))
    assert max(calls) < int(length, 16)


if __name__ == "__main__":
    source = Path(sys.argv[1]).read_bytes()
    if sys.argv[2] == "--debug":
        check_debug(source, sys.argv[3], sys.argv[4])
    else:
        directory = Path(sys.argv[3])
        check_sites(source, directory)
        check_edges(sys.argv[2], directory)
