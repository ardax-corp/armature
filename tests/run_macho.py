"""Run the entry of a freestanding linked Mach-O program until it returns 0.

There is no loader, so link with -no_fixup_chains and without imports.
"""
from pathlib import Path
import struct
import sys

from unicorn import Uc, UC_ARCH_X86, UC_MODE_64, UC_ARCH_ARM64, UC_MODE_ARM
from unicorn import arm64_const as arm
from unicorn import x86_const as x86

data = Path(sys.argv[1]).read_bytes()
magic, kind, _, filetype, count, _ = struct.unpack_from("<6I", data)
assert (magic, filetype) == (0xFEEDFACF, 2)
ARM = kind == 0x100000C
cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM) if ARM else Uc(UC_ARCH_X86, UC_MODE_64)
top, at, base, entry = 0x70000000, 32, None, None
cpu.mem_map(top - 0x100000, 0x101000)
for _ in range(count):
    tag, length = struct.unpack_from("<II", data, at)
    if tag == 0x19:
        name, address, span, offset, size = struct.unpack_from("<16s4Q", data, at + 8)
        if name.rstrip(b"\0") not in (b"__PAGEZERO", b"__LINKEDIT"):
            cpu.mem_map(address, (span + 4095) & -4096)
            cpu.mem_write(address, data[offset:offset + size])
            if name.rstrip(b"\0") == b"__TEXT":
                base = address - offset
    elif tag == 0x80000028:  # LC_MAIN
        entry, = struct.unpack_from("<Q", data, at + 8)
    at += length
if ARM:
    cpu.reg_write(arm.UC_ARM64_REG_LR, top)
    cpu.reg_write(arm.UC_ARM64_REG_CPACR_EL1, 3 << 20)
    sp, pc, stack, result = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC, top, arm.UC_ARM64_REG_W0
else:
    cpu.mem_write(top - 8, struct.pack("<Q", top))
    sp, pc, stack, result = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP, top - 8, x86.UC_X86_REG_EAX
cpu.reg_write(sp, stack)
cpu.emu_start(base + entry, top, count=10_000_000)
assert cpu.reg_read(pc) == top and cpu.reg_read(sp) == top, hex(cpu.reg_read(pc))
assert cpu.reg_read(result) == 0, cpu.reg_read(result)
