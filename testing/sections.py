"""Test-only slicing of the known, locally compiled Coil fixtures.

Only the driver knows body boundaries in general. These fixtures put their
non-inlined scalar functions next to one another immediately before main.
Keep inline scopes intact and replace the body count with one.
"""
from pathlib import Path
import re
import struct
import subprocess


def sections(fixture):
    archive = Path(f"target/{fixture}.ccoil").read_bytes()
    assert archive.count(b"CNMIR") == 1
    data = archive[archive.index(b"CNMIR"):]
    assert data[5] == 35, f"review new Coil native MIR version {data[5]}"
    offset = 10
    for _ in range(struct.unpack_from("<I", data, 6)[0]):
        offset += 4 + struct.unpack_from("<I", data, offset)[0] + 17
    header = data[:offset] + struct.pack("<I", 1)
    source = Path(f"adapters/fixtures/{fixture}.coil").read_text()
    names = re.findall(r"^fn (\w+)\(", source, re.M)
    assert names[-1] == "main"
    starts = []
    for name in names:
        key = re.escape(struct.pack("<I", len(name)) + name.encode())
        match, = re.finditer(key + b".{8}" + key, data, re.S)
        starts.append(match.start())
    for name, start, end in zip(names, starts, starts[1:]):
        assert start < end, name
        yield name, header + data[start:end]


def reject(data, message, name="sum"):
    path = Path("target/rejected.cnmir")
    path.write_bytes(data)
    run = subprocess.run(["target/test-section", "x86_64", name, path], capture_output=True)
    assert run.returncode and not run.stdout and message.encode() in run.stderr, run


def negative_cases():
    data = Path("target/sum.cnmir").read_bytes()
    reject(data[:5] + b"\x24" + data[6:], "format 35")
    reject(data[:6] + b"\xff" * 4, "truncated")
    reject(data[:-1], "truncated")
    reject(data + b"\x00", "trailing")
    reject(data, "wrong MIR function name", "bad")
    add = bytes([3, 0, 0]) + struct.pack("<III", 2, 0, 1)
    assert data.count(add) == 1
    reject(data.replace(add, b"\xff" + add[1:]), "unsupported MIR instruction")
    reject(data.replace(add, add[:-4] + b"\xff" * 4), "invalid MIR value index")
    reject(data.replace(add, bytes([3, 0, 1]) + add[3:]), "wrong type")


def recursion():
    (name, data), = sections("recursion")
    path = Path(f"target/{name}.cnmir")
    path.write_bytes(data)
    start = data.index(struct.pack("<I", len(name)) + name.encode()) + 4 + len(name)
    body, label = struct.unpack_from("<II", data, start)
    assert body != label
    wrong = data[:start + 4] + struct.pack("<I", body) + data[start + 8:]
    reject(wrong, "unbound MIR call target", name)
    for arch in ("x86_64", "aarch64", "riscv64"):
        obj = Path(f"target/{arch}-{name}.o")
        obj.write_bytes(subprocess.check_output(["target/test-section", arch, name, path]))
        relocations = subprocess.check_output(["readelf", "-rW", obj], text=True)
        assert relocations.count(name) == 2, relocations
    print("Recursive calls use the MIR entry label on all three targets")


def check():
    count = 0
    for fixture in ("integer", "floating", "boolean", "select"):
        for name, data in sections(fixture):
            path = Path(f"target/{name}.cnmir")
            path.write_bytes(data)
            for arch in ("x86_64", "aarch64", "riscv64"):
                actual = subprocess.check_output(["target/test-section", arch, name, path])
                assert actual == Path(f"target/{arch}-{name}.o").read_bytes(), (arch, name)
                count += 1
    print(count, "binary MIR objects match the text adapter")


if __name__ == "__main__":
    check()
    negative_cases()
    recursion()
    handled = subprocess.check_output(["target/test-section", "x86_64", "divide",
                                       "target/divide.cnmir", "report"])
    assert handled == Path("target/divide-handler.o").read_bytes()
