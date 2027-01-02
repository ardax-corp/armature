"""Run Zba and Zbb instructions in Unicorn 2.1.4, which predates both.

The semantics come from the RISC-V bit-manipulation specification. They are
checked against QEMU by scripts/check-cpu-features.sh.
"""
import unicorn as u
from unicorn import riscv_const as rv

WORD = (1 << 32) - 1
FULL = (1 << 64) - 1


def signed(x, bits):
    return x - (1 << bits) if x >> (bits - 1) & 1 else x


def rotated(x, n, bits):
    n %= bits
    return (x >> n | x << (bits - n)) & ((1 << bits) - 1)


def leading(x, bits):
    return bits - x.bit_length()


def trailing(x, bits):
    return (x & -x).bit_length() - 1 if x else bits


def extend(x):
    return signed(x & WORD, 32) & FULL


# (opcode, funct3, funct7) for register forms: name and function of rs1, rs2.
BINARY = {
    (0x33, 2, 0x10): ("sh1add", lambda a, b: (a << 1) + b),
    (0x33, 4, 0x10): ("sh2add", lambda a, b: (a << 2) + b),
    (0x33, 6, 0x10): ("sh3add", lambda a, b: (a << 3) + b),
    (0x3b, 0, 0x04): ("add.uw", lambda a, b: (a & WORD) + b),
    (0x33, 7, 0x20): ("andn", lambda a, b: a & ~b),
    (0x33, 1, 0x30): ("rol", lambda a, b: rotated(a, -b, 64)),
    (0x33, 5, 0x30): ("ror", lambda a, b: rotated(a, b, 64)),
    (0x3b, 1, 0x30): ("rolw", lambda a, b: extend(rotated(a & WORD, -b, 32))),
    (0x3b, 5, 0x30): ("rorw", lambda a, b: extend(rotated(a & WORD, b, 32))),
    (0x33, 4, 0x05): ("min", lambda a, b: min(signed(a, 64), signed(b, 64))),
    (0x33, 5, 0x05): ("minu", min),
    (0x33, 6, 0x05): ("max", lambda a, b: max(signed(a, 64), signed(b, 64))),
    (0x33, 7, 0x05): ("maxu", max),
}
# (opcode, funct3, imm[11:0]) for one source register.
UNARY = {
    (0x13, 1, 0x600): ("clz", lambda a: leading(a, 64)),
    (0x13, 1, 0x601): ("ctz", lambda a: trailing(a, 64)),
    (0x13, 1, 0x602): ("cpop", int.bit_count),
    (0x1b, 1, 0x600): ("clzw", lambda a: leading(a & WORD, 32)),
    (0x1b, 1, 0x601): ("ctzw", lambda a: trailing(a & WORD, 32)),
    (0x1b, 1, 0x602): ("cpopw", lambda a: (a & WORD).bit_count()),
    (0x13, 5, 0x6b8): ("rev8", lambda a: int.from_bytes(a.to_bytes(8, "big"), "little")),
}


def decode(word):
    """Name, function and source registers, or None for a baseline instruction."""
    key = word & 127, word >> 12 & 7
    rs1, rs2, immediate = word >> 15 & 31, word >> 20 & 31, word >> 20
    if (*key, word >> 25) in BINARY:
        return *BINARY[*key, word >> 25], (rs1, rs2)
    if (*key, immediate) in UNARY:
        return *UNARY[*key, immediate], (rs1,)
    if key == (0x13, 5) and immediate >> 6 == 0x18:
        return "rori", lambda a: rotated(a, immediate & 63, 64), (rs1,)
    if key == (0x1b, 5) and immediate >> 5 == 0x30:
        return "roriw", lambda a: extend(rotated(a & WORD, immediate & 31, 32)), (rs1,)
    return None


def install(cpu, code, base):
    """Execute every optional instruction in this code from a hook."""
    for at in range(0, len(code) - 3, 4):
        word = int.from_bytes(code[at:at + 4], "little")
        found = decode(word)
        if not found:
            continue
        _, function, sources = found
        rd = word >> 7 & 31

        def step(uc, address, length, data, function=function, sources=sources, rd=rd):
            values = [uc.reg_read(rv.UC_RISCV_REG_X0 + r) & FULL for r in sources]
            if rd:
                uc.reg_write(rv.UC_RISCV_REG_X0 + rd, function(*values) & FULL)
            uc.reg_write(rv.UC_RISCV_REG_PC, address + 4)

        cpu.hook_add(u.UC_HOOK_CODE, step, begin=base + at, end=base + at)
