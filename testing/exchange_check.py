"""Check the exact ordering and retry instructions, even in single-threaded QEMU."""
from pathlib import Path
import struct
import subprocess
import sys

from elf_functions import functions


def bit_ops(arch):
    for op in ("and", "or", "xor"):
        if arch == "aarch64":
            logic = {"and": "and", "or": "orr", "xor": "eor"}[op]
            body = f"""1: ldaxr x2,[x0]
{logic} x3,x2,x1
stlxr w4,x3,[x0]
cbnz w4,1b
mov x0,x2"""
        elif arch == "riscv64":
            body = f"amo{op}.d.aqrl a0,a1,(a0)"
        else:
            ptr, mask = ("%rcx", "%rdx") if arch == "x86_64-windows" else ("%rdi", "%rsi")
            body = f"""movq ({ptr}),%rax
1: movq %rax,%r8
{op}q {mask},%r8
lock cmpxchgq %r8,({ptr})
jne 1b"""
        yield f"fetch_{op}_word", body


def check(profile, machine, exchange):
    arch = profile.split("+")[0]
    flags = ["-march=rv64imafd", "-mabi=lp64d"] if arch == "riscv64" else []
    ref = work / f"{profile}-ref.o"
    for group, ops in (("exchange", [("exchange_word", exchange)]), ("bits", bit_ops(arch))):
        source = ".text\n"
        for name, body in ops:
            source += f""".globl {name}
.type {name},@function
{name}:
{body}
ret
.size {name},.-{name}
"""
        subprocess.run(["clang", f"--target={arch}-linux-gnu", *flags, "-x", "assembler",
                        "-c", "-", "-o", ref], input=source, text=True, check=True)
        obj = work / f"{profile}-{group}.o"
        assert functions(obj, machine) == functions(ref, machine), (profile, group)
        if arch == "riscv64":
            tags = subprocess.check_output(["readelf", "-A", obj], text=True)
            assert "_a2p1_" in tags, tags


def coff_text(path):
    data = path.read_bytes()
    assert data[:2] == b"\x64\x86" and data[20:28] == b".text\0\0\0"
    size, offset = struct.unpack_from("<II", data, 36)
    return data[offset:offset + size]


def check_windows():
    # Win64 uses RCX and RDX. Check the locked retry even on a Linux host.
    ref = work / "windows-ref.obj"
    expected = bytearray()
    for _, body in bit_ops("x86_64-windows"):
        subprocess.run(["clang", "--target=x86_64-pc-windows-msvc", "-x", "assembler",
                        "-c", "-", "-o", ref], input=f".text\n{body}\nret\n", text=True, check=True)
        expected.extend(b"\x90" * (-len(expected) % 16))
        expected.extend(coff_text(ref))
    assert coff_text(work / "x86_64-windows-bits.o") == expected


work = Path(sys.argv[1])
check("x86_64", 62, "movq %rsi,%rax\nxchgq %rax,(%rdi)")
check("aarch64", 183, """1: ldaxr x2,[x0]
stlxr w4,x1,[x0]
cbnz w4,1b
mov x0,x2""")
check("riscv64+a", 243, "amoswap.d.aqrl a0,a1,(a0)")
check_windows()
