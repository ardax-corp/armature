"""Decode displacement choices and execute accesses with aligned effective addresses."""
from itertools import product
from pathlib import Path
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

DATA = 0x100000800
STACK = 0x300000
CODE = 0x10000
INITIAL = bytes.fromhex("99aabbccddeeff88")
VALUE = 0x1122334455667788


def cases(arch):
    # Locations 32 and 33 force the pointer and value through stack slots.
    bases = {"x86_64": (7, 12, 13, 32), "aarch64": (0, 32), "riscv64": (10, 32)}
    src, dst = {"x86_64": (6, 0), "aarch64": (1, 2), "riscv64": (11, 12)}[arch]
    for op, w, base in product(range(13, 21), (32, 64), bases[arch]):
        width = (w // 8, 1, 2, 1, 2, w // 8, 1, 2)[op - 13]
        maximum = 4095 * width
        for off in sorted({-2147483648, -2147483647, -65537, -4096, -2049, -2048,
                           -257, -256, -129, -128, -1, 0, 1, 127, 128, 255, 256, 257,
                           2047, 2048, maximum - 1, maximum, maximum + 1, maximum + width,
                           65537, 2147481599, 2147481600, 2147483647}):
            yield (op, w, base, 33 if base == 32 else src, dst, off), width


def check(arch):
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        sp = x86.UC_X86_REG_RSP
        regs = {0: x86.UC_X86_REG_RAX, 6: x86.UC_X86_REG_RSI, 7: x86.UC_X86_REG_RDI,
                12: x86.UC_X86_REG_R12, 13: x86.UC_X86_REG_R13}
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        sp = arm.UC_ARM64_REG_SP
        regs = {i: arm.UC_ARM64_REG_X0 + i for i in range(3)}
    else:
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
        sp = rv.UC_RISCV_REG_SP
        regs = {i: rv.UC_RISCV_REG_X0 + i for i in range(10, 13)}
    decoder.detail = True
    cpu.mem_map(CODE, 0x20000)
    cpu.mem_map(DATA - 2048, 4096)
    cpu.mem_map(STACK, 4096)
    cpu.reg_write(sp, STACK)
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "offsets"
        path.write_bytes(b"".join(struct.pack("<5Bq", *case) for case, _ in cases(arch)))
        data = subprocess.check_output(["target/test-encode", arch, path])
    pos = 0
    for i, (case, width) in enumerate(cases(arch)):
        op, w, base, src, dst, off = case
        length = data[pos]
        code = data[pos + 1:pos + 1 + length]
        pos += length + 1
        pc = CODE + i * 64
        insns = list(decoder.disasm(code, pc))
        assert length and sum(ins.size for ins in insns) == length
        final = insns[-1]
        if arch == "x86_64":
            size = 0 if off == 0 and base != 13 else 1 if -128 <= off <= 127 else 4
            # Infer encoded bytes from ModRM. Capstone reports the operand size
            # for some 0x66-prefixed stores with a 32-bit displacement.
            assert (0, 1, 4)[final.modrm >> 6] == size, (case, final.op_str)
        elif base != 32:
            if arch == "aarch64":
                scaled = 0 <= off <= 4095 * width and off % width == 0
                unscaled = not scaled and -256 <= off <= 255
                assert (len(insns) == 1) == (scaled or unscaled), case
                assert final.mnemonic.startswith(("ldur", "stur")) == unscaled, case
            else:
                assert (len(insns) == 1) == (-2048 <= off <= 2047), case
        if base == 32:
            cpu.mem_write(STACK, struct.pack("<QQ", DATA - off, VALUE))
        else:
            cpu.reg_write(regs[base], DATA - off)
            cpu.reg_write(regs[src], VALUE)
        cpu.mem_write(DATA, INITIAL)
        cpu.mem_write(pc, code)
        cpu.emu_start(pc, pc + length, count=16)
        expected = INITIAL
        if op >= 18:
            expected = VALUE.to_bytes(8, "little")[:width] + INITIAL[width:]
        else:
            value = int.from_bytes(INITIAL[:width], "little", signed=op in (16, 17))
            mask = (1 << w) - 1
            assert cpu.reg_read(regs[dst]) & mask == value & mask, (arch, case, code.hex())
        assert cpu.mem_read(DATA, 8) == expected, (arch, case, code.hex())
        if base != 32:
            assert cpu.reg_read(regs[base]) == DATA - off and cpu.reg_read(regs[src]) == VALUE
    assert pos == len(data)
    print(arch, i + 1, "displacement cases passed")


for target in ("x86_64", "aarch64", "riscv64"):
    check(target)
