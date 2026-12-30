"""Check fixed-arity overload keys against the inner name and parameter list."""
from pathlib import Path
import struct
import subprocess
import sys

work = Path(sys.argv[1])
archive = work / "overloads.ccoil"
driver = "scripts/archive-object.sh"
names = ["adjust#1.0", "adjust#1.1"]
for arch in ("x86_64", "aarch64", "riscv64", "x86_64-macos", "aarch64-macos", "x86_64-windows"):
    obj = work / f"{arch}-overloads.o"
    subprocess.run([driver, archive, "--closure", "apply_both", arch, obj,
                    "--debug-lines", "--optimize"], check=True)
    data = obj.read_bytes()
    for name in names:
        assert name.encode() + b"\0" in data, (arch, name)
    if arch == "x86_64":
        subprocess.run(["cc", "-O2", "tests/overloads.c", obj, "-o", work / "overloads"], check=True)
        subprocess.run([work / "overloads"], check=True)


def field(name):
    return struct.pack("<I", len(name)) + name.encode()


body = subprocess.check_output(["target/archive-build/debug/armature-select", archive, names[0]])
at = body.rindex(field(names[0]))
inner = at + len(field(names[0])) + 8
assert body[inner:].startswith(field("adjust"))
path = work / "overloads.cnmir"
for key, diagnostic in [
    ("adjust#2.0", "wrong MIR overload arity"),
    ("adjusx#1.0", "wrong MIR function name"),
    ("adjust#1", "invalid MIR overload key"),
    ("adjust#01.0", "invalid MIR overload key"),
    ("adjust#1.4294967296", "invalid MIR overload key"),
    ("adjust#1.0x", "invalid MIR overload key"),
    ("adjust#rest1.0", "invalid MIR overload key"),
]:
    path.write_bytes(body[:at] + field(key) + body[at + len(field(names[0])):])
    run = subprocess.run(["target/armature-emit", "x86_64", key, path], capture_output=True)
    assert run.returncode and not run.stdout and diagnostic.encode() in run.stderr, (key, run)
print("Overload calls, symbols and invalid keys checked")
