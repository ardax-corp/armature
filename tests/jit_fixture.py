"""Check cross-built JIT fixtures before handing them to native CI."""

import sys
from pathlib import Path
from struct import pack, unpack_from

from unicorn import (
    Uc, UC_ARCH_ARM64, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, UC_MODE_ARM,
    UC_PROT_EXEC, UC_PROT_READ,
)
from unicorn.arm64_const import (
    UC_ARM64_REG_LR, UC_ARM64_REG_SP, UC_ARM64_REG_X0, UC_ARM64_REG_X29,
)
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RCX, UC_X86_REG_RDI, UC_X86_REG_RSP,
)

target = sys.argv[1]
windows = target == "windows"
arm = target == "aarch64-macos"
fixture = Path(f"target/{target}-jit.bin").read_bytes()
size, ro, rw, frames, entry, slot, data = unpack_from("<7I", fixture)
image = fixture[28:]
assert len(image) == size and entry < ro <= slot < frames < rw <= data < size
callback = unpack_from("<Q", image, slot)[0]
stack = 0x80000000
stop = stack + 0x10000
mask = (1 << 64) - 1

if arm:
    arch, mode = UC_ARCH_ARM64, UC_MODE_ARM
    arg = result = UC_ARM64_REG_X0
    stack_reg, frame_reg = UC_ARM64_REG_SP, UC_ARM64_REG_X29
    ret = pack("<I", 0xd65f03c0)
else:
    arch, mode = UC_ARCH_X86, UC_MODE_64
    arg = UC_X86_REG_RCX if windows else UC_X86_REG_RDI
    result = UC_X86_REG_RAX
    stack_reg, frame_reg = UC_X86_REG_RSP, UC_X86_REG_RBP
    ret = b"\xc3"


def call_host(cpu, pc, length, expected):
    sp = cpu.reg_read(stack_reg)
    assert sp % 16 == (0 if arm else 8)
    assert cpu.reg_read(arg) == expected & mask
    if windows:
        # A Win64 callee owns all four home slots, even with one argument.
        cpu.mem_write(sp + 8, b"!" * 32)
    cpu.reg_write(arg, 0)
    cpu.reg_write(result, (2 * expected + 1) & mask)


for base in (0x10000000, 0x500000000):
    for x in (-7, 0, 14, 1 << 40):
        cpu = Uc(arch, mode)
        cpu.mem_map(base, size)
        cpu.mem_write(base, image)
        cpu.mem_protect(base, ro, UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_protect(base + ro, rw - ro, UC_PROT_READ)
        cpu.mem_map(callback, 4096)
        cpu.mem_write(callback, ret)
        cpu.hook_add(UC_HOOK_CODE, call_host, x, callback, callback)
        cpu.mem_map(stack, 0x10000)
        top = stop - (32 if windows else 0)
        if arm:
            cpu.reg_write(UC_ARM64_REG_LR, stop)
            cpu.reg_write(stack_reg, top)
        else:
            cpu.mem_write(top - 8, pack("<Q", stop))
            cpu.reg_write(stack_reg, top - 8)
        cpu.reg_write(frame_reg, 12345)
        cpu.reg_write(arg, x & mask)
        cpu.emu_start(base + entry, stop, count=1000)
        assert cpu.reg_read(stack_reg) == top
        assert cpu.reg_read(frame_reg) == 12345
        assert cpu.reg_read(result) == (3 * x + 1) & mask
print(f"{target} JIT imports and stack restoration passed at two image bases")
