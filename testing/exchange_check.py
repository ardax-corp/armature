"""Check the exact ordering and retry instructions, even in single-threaded QEMU."""
from pathlib import Path
import subprocess
import sys

from elf_functions import functions


def check(profile, machine, assembly):
    arch = profile.split("+")[0]
    flags = ["-march=rv64imafd", "-mabi=lp64d"] if arch == "riscv64" else []
    ref = work / f"{profile}-ref.o"
    source = f""".text
.globl exchange_word
.type exchange_word,@function
exchange_word:
{assembly}
ret
.size exchange_word,.-exchange_word
"""
    subprocess.run(["clang", f"--target={arch}-linux-gnu", *flags, "-x", "assembler",
                    "-c", "-", "-o", ref], input=source, text=True, check=True)
    obj = work / f"{profile}-exchange.o"
    actual = functions(obj, machine)
    assert set(actual) == {"exchange_word"}
    assert actual == functions(ref, machine), profile
    if arch == "riscv64":
        tags = subprocess.check_output(["readelf", "-A", obj], text=True)
        assert "_a2p1_" in tags, tags


work = Path(sys.argv[1])
check("x86_64", 62, "movq %rsi,%rax\nxchgq %rax,(%rdi)")
check("aarch64", 183, """1: ldaxr x2,[x0]
stlxr w4,x1,[x0]
cbnz w4,1b
mov x0,x2""")
check("riscv64+a", 243, "amoswap.d.aqrl a0,a1,(a0)")
