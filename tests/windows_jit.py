"""Check the cross-built Windows fixture before handing it to native CI."""

from pathlib import Path
from struct import pack, unpack_from

from unicorn import Uc, UC_ARCH_X86, UC_HOOK_CODE, UC_MODE_64, UC_PROT_READ, UC_PROT_EXEC
from unicorn.x86_const import (
    UC_X86_REG_RAX, UC_X86_REG_RBP, UC_X86_REG_RCX, UC_X86_REG_RSP,
)

fixture = Path("target/windows-jit.bin").read_bytes()
size, ro, rw, frames, entry, slot, data = unpack_from("<7I", fixture)
image = fixture[28:]
assert len(image) == size and entry < ro <= slot < frames < rw <= data < size
callback = unpack_from("<Q", image, slot)[0]
stack = 0x80000000
stop = stack + 0x10000
mask = (1 << 64) - 1


def call_host(cpu, pc, length, expected):
    sp = cpu.reg_read(UC_X86_REG_RSP)
    assert sp % 16 == 8
    assert cpu.reg_read(UC_X86_REG_RCX) == expected & mask
    # A callee owns all four home slots, even with only one argument.
    cpu.mem_write(sp + 8, b"!" * 32)
    cpu.reg_write(UC_X86_REG_RCX, 0)
    cpu.reg_write(UC_X86_REG_RAX, (2 * expected + 1) & mask)


for base in (0x10000000, 0x500000000):
    for x in (-7, 0, 14, 1 << 40):
        cpu = Uc(UC_ARCH_X86, UC_MODE_64)
        cpu.mem_map(base, size)
        cpu.mem_write(base, image)
        cpu.mem_protect(base, ro, UC_PROT_READ | UC_PROT_EXEC)
        cpu.mem_protect(base + ro, rw - ro, UC_PROT_READ)
        cpu.mem_map(callback, 4096)
        cpu.mem_write(callback, b"\xc3")  # ret
        cpu.hook_add(UC_HOOK_CODE, call_host, x, callback, callback)
        cpu.mem_map(stack, 0x10000)
        sp = stop - 40
        cpu.mem_write(sp, pack("<Q", stop))
        cpu.reg_write(UC_X86_REG_RSP, sp)
        cpu.reg_write(UC_X86_REG_RBP, 12345)
        cpu.reg_write(UC_X86_REG_RCX, x & mask)
        cpu.emu_start(base + entry, stop, count=1000)
        assert cpu.reg_read(UC_X86_REG_RSP) == sp + 8
        assert cpu.reg_read(UC_X86_REG_RBP) == 12345
        assert cpu.reg_read(UC_X86_REG_RAX) == (3 * x + 1) & mask
print("Win64 JIT imports and home space passed at two image bases")
