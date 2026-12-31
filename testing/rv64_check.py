"""Decode RV64 instructions independently and execute signed boundary cases."""
from itertools import product
from pathlib import Path
import random
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import riscv_const as rv

MASK = (1 << 64) - 1
REGS = [5, 6, 7, *range(10, 18), 28, 29, 30]
BASE = 0x200000
SP = 0x500000
A0 = rv.UC_RISCV_REG_A0
PC = rv.UC_RISCV_REG_PC


def signed(x, bits):
    sign = 1 << (bits - 1)
    return (x & (sign - 1)) - (x & sign)


def cases():
    limits = [-2049, -2048, -2047, -1, 0, 1, 2047, 2048, 2049,
              -(1 << 63), -(1 << 31) - 1, -(1 << 31), (1 << 31) - 1,
              1 << 31, 0xffffffff, (1 << 63) - 1, 0x123456789abcdef0]
    rng = random.Random(23)
    for bits in (32, 64):
        for value in limits + [signed(rng.getrandbits(64), 64) for _ in range(512)]:
            yield 0, bits, 0, 0, rng.choice(REGS), value
        for op, a, b, d in product(range(1, 10), REGS, REGS, REGS):
            yield op, bits, a, b, d, 0
        for op, left, n in product(range(1, 10), (0, 1), limits):
            yield 31, bits, op, left, 0, n
    for op, size in product((22, 23), (16, 2032, 2048, 2064, 4080, 6144, 6160, 65536)):
        yield op, 64, 0, 0, 0, size
    for op, slot in product((24, 25), (0, 255, 256, 257, 509, 755, 8192, 12543)):
        yield op, 64, 5, 0, 0, slot
    for op, delta in product((26, 27), (-1048576, -4100, -4096, -4092, 4092, 4096, 4100, 1048572)):
        yield op, 64, 10, 0, 0, delta


def test_selections(cpu, pc, code, case):
    _, bits, op, left, _, n = case
    mask = (1 << bits) - 1
    k = n & mask
    assert code[-4:] == b"\x67\x80\0\0"
    for value in (0, mask, (mask >> 1), 1 << (bits - 1), k, (k + 1) & mask):
        a, b = (k, value) if left else (value, k)
        want = (a + b, a - b, a * b, a & b, a | b, a ^ b, a == b,
                signed(a, bits) < signed(b, bits), a < b)[op - 1]
        cpu.reg_write(A0, signed(value, bits) & MASK)
        cpu.emu_start(pc, pc + len(code) - 4, count=20)
        assert cpu.reg_read(A0) == signed(want, bits) & MASK, (case, value, code.hex())


def check():
    decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
    cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
    cpu.mem_map(BASE - 0x100000, 0x240000)
    cpu.mem_map(SP - 65536, 65536 + 102400)
    probes = []

    def record_probe(emu, access, address, size, value, context):
        assert size == 8 and emu.reg_read(rv.UC_RISCV_REG_SP) == SP
        probes.append(SP - address)

    cpu.hook_add(u.UC_HOOK_MEM_READ, record_probe, begin=SP - 65536, end=SP - 1)
    pc = BASE
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "requests"
        path.write_bytes(b"".join(struct.pack("<5Bq", *case) for case in cases()))
        data = subprocess.check_output(["target/test-encode", "riscv64", path])
    pos = 0
    for count, case in enumerate(cases(), 1):
        op, bits, a, b, d, n = case
        size = data[pos]
        code = data[pos + 1:pos + 1 + size]
        pos += size + 1
        decoded = list(decoder.disasm_lite(code, pc))
        assert size and len(decoded) * 4 == size, (case, code.hex())
        if 1 <= op <= 9:
            name = "add sub mul and or xor xor slt sltu".split()[op - 1]
            if bits == 32 and op <= 3:
                name += "w"
            dst, lhs, rhs = [decoder.reg_name(i + 1) for i in (d, a, b)]
            want = [(name, f"{dst}, {lhs}, {rhs}")]
            if op == 7:
                want.append(("seqz", f"{dst}, {dst}"))
            assert [(i[2], i[3]) for i in decoded] == want, (case, decoded, want)
            continue
        cpu.mem_write(pc, code)
        if op == 31:
            test_selections(cpu, pc, code, case)
        elif op in (26, 27):
            for value in (0, 1):
                cpu.reg_write(A0, value)
                taken = op == 27 or value == 0
                end = pc + size - 4 + n if taken else pc + size
                cpu.emu_start(pc, end, count=2)
                assert cpu.reg_read(PC) == end, case
        else:
            cpu.reg_write(rv.UC_RISCV_REG_SP, SP)
            cpu.reg_write(rv.UC_RISCV_REG_T0, MASK)
            if op == 25:
                cpu.mem_write(SP + 8 * n, struct.pack("<Q", n))
            probes.clear()
            cpu.emu_start(pc, pc + size, count=size // 4)
            assert cpu.reg_read(PC) == pc + size, case
            if op == 0:
                assert cpu.reg_read(rv.UC_RISCV_REG_X0 + d) == signed(n, bits) & MASK, case
            elif op in (22, 23):
                assert cpu.reg_read(rv.UC_RISCV_REG_SP) == SP + (-n if op == 22 else n)
                if op == 22 and n >= 2048:
                    assert probes and probes[0] <= 2048 and probes[-1] == n, (case, probes)
                    assert all(0 < b - a <= 4096 for a, b in zip(probes, probes[1:]))
                else:
                    assert not probes, (case, probes)
            elif op == 24:
                assert cpu.mem_read(SP + 8 * n, 8) == bytes([255]) * 8
            else:
                assert cpu.reg_read(rv.UC_RISCV_REG_T0) == n
        pc += max(64, size)
    assert pos == len(data)
    print("riscv64", count, "encoding cases passed")


check()
