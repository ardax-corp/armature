"""Execute the same ELF function for both architectures, independent of host."""
from pathlib import Path
import random
import struct
import sys

from unicorn import Uc, UC_ARCH_ARM64, UC_ARCH_X86, UC_MODE_ARM, UC_MODE_64
from unicorn.arm64_const import UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_LR
from unicorn.x86_const import UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX, UC_X86_REG_RSP

BASE = 0x10000
STOP = BASE + 4096
MASK = (1 << 64) - 1


def check(arch, machine, cpu, arg0, arg1, result):
    obj = (Path(sys.argv[1]) / (arch + ".o")).read_bytes()
    assert obj[:6] == b"\x7fELF\x02\x01"
    assert struct.unpack_from("<HH", obj, 16) == (1, machine)
    table, = struct.unpack_from("<Q", obj, 40)
    offset, size = struct.unpack_from("<QQ", obj, table + 64 + 24)
    assert 0 < size < 4096
    cpu.mem_map(BASE, 8192)
    cpu.mem_write(BASE, obj[offset:offset + size])
    rng = random.Random(42)
    for _ in range(512):
        a, b = rng.getrandbits(64), rng.getrandbits(64)
        cpu.reg_write(arg0, a)
        cpu.reg_write(arg1, b)
        if arch == "aarch64":
            cpu.reg_write(UC_ARM64_REG_LR, STOP)
        else:
            cpu.reg_write(UC_X86_REG_RSP, STOP + 8)
            cpu.mem_write(STOP + 8, struct.pack("<Q", STOP))
        cpu.emu_start(BASE, STOP, count=128)
        mask = a | (-17 & (0xffffffff ^ b))
        expected = (((a + b * (0x123456789abcdef0 - mask)) * a) ^ b) & MASK
        assert cpu.reg_read(result) == expected, (arch, a, b)
    print(arch, "cross execution passed")


check("x86_64", 62, Uc(UC_ARCH_X86, UC_MODE_64),
      UC_X86_REG_RDI, UC_X86_REG_RSI, UC_X86_REG_RAX)
check("aarch64", 183, Uc(UC_ARCH_ARM64, UC_MODE_ARM),
      UC_ARM64_REG_X0, UC_ARM64_REG_X1, UC_ARM64_REG_X0)
