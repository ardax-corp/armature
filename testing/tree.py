"""Check source sites and reject malformed final-arm bindings in sum_tree."""
from pathlib import Path
import struct
import subprocess
import sys


def check_sites(source, work):
    rows = [list(map(int, row.split())) for row in
            (work / "x86_64-normal.sites").read_text().splitlines()]
    # The discriminant uses the argument, which has no instruction span.
    # Recursive calls are recorded before the checked arithmetic pass.
    assert [row[:3] for row in rows] == [[i, 0, v] for i, v in enumerate([0, 1, 4, 6, 5, 7])], rows
    start = source.index(b"return match t")
    match = source[start:source.index(b"};", start) + 1]
    spans = [source[row[4]:row[5]].strip() for row in rows]
    assert spans == [b"", match, b"sum_tree(left)", b"sum_tree(right)",
                     b"v + sum_tree(left)", b"v + sum_tree(left) + sum_tree(right)"], spans


def check_bindings(emitter, work):
    data = (work / "example.cnmir").read_bytes()
    assert data.startswith(b"CNMIR\x23"), "review new Coil native MIR version"

    def reject(original, forged, diagnostic):
        assert data.count(original) == 1
        bad = work / "invalid.cnmir"
        bad.write_bytes(data.replace(original, forged))
        run = subprocess.run([emitter, "x86_64", "sum_tree", bad, "--coil-unwind", "report_panic"],
                             capture_output=True)
        assert run.returncode and not run.stdout and diagnostic in run.stderr, run

    def binding(dst, parent, slot):
        return struct.pack("<B3I", 18, dst, parent, slot)

    # A final arm must bind consecutive slots of the same borrowed
    # parent, with distinct definitions that do not replace arguments.
    original = binding(3, 0, 2)
    for forged in (binding(3, 0, 3), binding(3, 2, 2), binding(2, 0, 2), binding(0, 0, 2)):
        reject(original, forged, b"match payload binding")

    # Read the actual call label, which varies with the toolkit. Only
    # a recursive call on a borrowed child is valid in this final arm.
    def call(target, child, dst=4):
        return struct.pack("<BIB4I", 8, dst, 0, 0, target, 1, child)

    pos = data.index(original) + len(original)
    label, = struct.unpack_from("<I", data, pos + 10)
    reject(call(label, 2), call(label + 1, 2), b"expected recursive MIR payload call")
    reject(call(label, 2), call(label, 0), b"expected borrowed MIR child")

    # A call outside the final arm can have effects that invalidate
    # a sibling borrow. Replace the leaf constant in the later block.
    leaf = struct.pack("<IIBQI", 2, 1, 0, 0, 8)
    reject(leaf, leaf[:8] + call(label + 1, 0, 8), b"expected read-only MIR traversal")


if __name__ == "__main__":
    directory = Path(sys.argv[3])
    check_sites(Path(sys.argv[1]).read_bytes(), directory)
    check_bindings(sys.argv[2], directory)
