"""Execute the same ELF function for both architectures, independent of host."""
from pathlib import Path
import random
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_ARCH_X86, UC_MODE_ARM, UC_MODE_64
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_LR, UC_ARM64_REG_PC
from unicorn.x86_const import UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX, UC_X86_REG_RSP, UC_X86_REG_RIP

BASE = 0x10000
STOP = BASE + 4096
MASK = (1 << 64) - 1


def reference(a, b):
    mask = a | (-17 & (0xffffffff ^ b))
    return (((a + b * (0x123456789abcdef0 - mask)) * a) ^ b) & MASK


def flow(a, b):
    sign = 1 << 63
    if a == b:
        x = 7
    elif (a ^ sign) < (b ^ sign):
        x = 3 + (a < b)
    else:
        x = a - b
    x = (2 * x) & MASK
    while x & 15:
        x = (2 * x) & MASK
    return x


def check(arch, machine, cpu, arg0, arg1, result, suffix, oracle):
    obj = (Path(sys.argv[1]) / (arch + suffix + ".o")).read_bytes()
    assert obj[:6] == b"\x7fELF\x02\x01"
    assert struct.unpack_from("<HH", obj, 16) == (1, machine)
    table, = struct.unpack_from("<Q", obj, 40)
    offset, size = struct.unpack_from("<QQ", obj, table + 64 + 24)
    assert 0 < size < 4096
    cpu.mem_map(BASE, 8192)
    cpu.mem_write(BASE, obj[offset:offset + size])
    rng = random.Random(42)
    edges = [0, 1, (1 << 63) - 1, 1 << 63, MASK]
    cases = [(a, b) for a in edges for b in edges]
    cases.extend((rng.getrandbits(64), rng.getrandbits(64)) for _ in range(512))
    for a, b in cases:
        cpu.reg_write(arg0, a)
        cpu.reg_write(arg1, b)
        if arch == "aarch64":
            cpu.reg_write(UC_ARM64_REG_LR, STOP)
        else:
            cpu.reg_write(UC_X86_REG_RSP, STOP + 8)
            cpu.mem_write(STOP + 8, struct.pack("<Q", STOP))
        cpu.emu_start(BASE, STOP, count=128)
        pc = UC_ARM64_REG_PC if arch == "aarch64" else UC_X86_REG_RIP
        assert cpu.reg_read(pc) == STOP, (arch, suffix, "failed to return")
        assert cpu.reg_read(result) == oracle(a, b), (arch, suffix, a, b)
    print(arch + suffix, len(cases), "cross executions passed")


for suffix, oracle in [("", reference), ("-flow", flow)]:
    check("x86_64", 62, Uc(UC_ARCH_X86, UC_MODE_64),
          UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX, suffix, oracle)
    check("aarch64", 183, Uc(UC_ARCH_ARM64, UC_MODE_ARM),
          UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X0, suffix, oracle)
