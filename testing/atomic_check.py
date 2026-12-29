"""Check the complete helpers against Clang, including ordering and retries."""
from pathlib import Path
import struct
import subprocess

from elf_functions import functions
from sections import fixture_bodies, reject


def assembly(arch):
    if arch == "x86_64":
        return ("movq %rsi,%rax\nlock cmpxchgq %rdx,(%rdi)\nret",
                "movq %rsi,%rax\nlock xaddq %rax,(%rdi)\nret")
    if arch == "aarch64":
        return ("""1: ldaxr x3,[x0]
cmp x3,x1
b.ne 2f
stlxr w4,x2,[x0]
cbnz w4,1b
mov x0,x3
ret
2: clrex
mov x0,x3
ret""", """1: ldaxr x2,[x0]
add x3,x2,x1
stlxr w4,x3,[x0]
cbnz w4,1b
mov x0,x2
ret""")
    # Use byte displacements so the assembler resolves both branches.
    return ("""lr.d.aqrl t0,(a0)
bne t0,a1,12
sc.d.rl t1,a2,(a0)
bnez t1,-12
mv a0,t0
ret""", "amoadd.d.aqrl a0,a1,(a0)\nret")


def check(arch, machine):
    symbols = ["armature_cas64", "armature_fetch_add64"]
    source = ".text\n"
    for name, body in zip(symbols, assembly(arch)):
        source += f".globl {name}\n.type {name},@function\n{name}:\n{body}\n.size {name},.-{name}\n"
    flags = ["-march=rv64imafd", "-mabi=lp64d"] if arch == "riscv64" else []
    ref = Path(f"target/{arch}-atomic-ref.o")
    subprocess.run(["clang", f"--target={arch}-linux-gnu", *flags, "-x", "assembler",
                    "-c", "-", "-o", ref], input=source, text=True, check=True)
    obj = Path(f"target/{arch}-atomics.o")
    profile = arch + "+a" if arch == "riscv64" else arch
    obj.write_bytes(subprocess.check_output([driver, profile, "--atomic-runtime"]))
    actual = functions(obj, machine)
    assert set(actual) == set(symbols)
    assert actual == functions(ref, machine), arch
    caller = Path(f"target/{arch}-atomic-calls.o")
    caller.write_bytes(subprocess.check_output([
        driver, arch, names, path, "--host", "278", symbols[0], "i64,i64,i64,i64",
        "--host", "279", symbols[1], "i64,i64,i64"]))
    if arch == "riscv64":
        for file, enabled in ((obj, True), (caller, False)):
            tags = subprocess.check_output(["readelf", "-A", file], text=True)
            assert ("_a2p1_" in tags) == enabled, tags
    print(arch, "atomic helpers match Clang")


driver = "target/test-section"
header, bodies = fixture_bodies("atomic")
names = ",".join(bodies)
path = Path("target/atomic.cnmir")
data = header + struct.pack("<I", len(bodies)) + b"".join(bodies.values())
path.write_bytes(data)
reject(data, "unsupported MIR host 278", names, "--allow-memory")
baseline = subprocess.run([driver, "riscv64", "--atomic-runtime"], capture_output=True)
assert baseline.returncode and not baseline.stdout and b"riscv64+a" in baseline.stderr
for arch, machine in [("x86_64", 62), ("aarch64", 183), ("riscv64", 243)]:
    check(arch, machine)
