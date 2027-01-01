"""Execute bit operations, shifts, rotations, high products and division with aliased registers and spills."""
from itertools import product
from pathlib import Path
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

CODE, STACK, STOP = 0x10000, 0x90000, 0x91000
MASK = (1 << 64) - 1
SHIFTS = range(17, 22)
DIVISIONS = range(22, 26)
HIGH = range(26, 28)
UNARY = range(4)
CHECKED = range(6)
COUNTS = (0, 1, 7, 31, 32, 33, 63, 64, 65, -1, -32, -(1 << 63), (1 << 63) - 1)
VALUES = (0, 1, -1, 0x8000000080000000, 0x12345678abcdef81)


def expected(op, width, x, count):
    sign = 1 << (width - 1)
    mask = 2 * sign - 1
    x &= mask
    if op in UNARY:
        return (int.from_bytes(x.to_bytes(width // 8, "little"), "big"),
                width - x.bit_length(), (x & -x).bit_length() - 1 if x else width,
                x.bit_count())[op]
    if op in HIGH:
        y = count & mask
        if op == 26:
            x, y = (x ^ sign) - sign, (y ^ sign) - sign
        return (x * y >> width) & mask
    if op in DIVISIONS:
        y = count & mask
        if not y:
            return mask if op < 24 else x
        if op in (22, 24):
            y = (y ^ sign) - sign
            x = (x ^ sign) - sign
        # Python // rounds down. Truncate toward zero without losing precision.
        q = abs(x) // abs(y)
        if (x < 0) != (y < 0):
            q = -q
        return (q if op < 24 else x - q * y) & mask
    n = count % width
    signed = (x ^ sign) - sign
    # Rotate via a doubled bit pattern, independent of the target sequences.
    both = (x << width) | x
    return (x << n, signed >> n, x >> n, both >> (width - n), both >> n)[op - 17] & mask


def check(arch, ops):
    implicit_pair = ops in (DIVISIONS, HIGH)
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        regs = {0: x86.UC_X86_REG_RAX, 1: x86.UC_X86_REG_RCX,
                7: x86.UC_X86_REG_RDI, 9: x86.UC_X86_REG_R9}
        if implicit_pair:
            regs.update({2: x86.UC_X86_REG_RDX, 6: x86.UC_X86_REG_RSI})
        arg, result, sp, link = 7, 0, x86.UC_X86_REG_RSP, None
        pc = x86.UC_X86_REG_RIP
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        regs = {i: arm.UC_ARM64_REG_X0 + i for i in (0, 1, 9)}
        arg, result, sp, link = 0, 0, arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_LR
        pc = arm.UC_ARM64_REG_PC
    else:
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        regs = {i: rv.UC_RISCV_REG_X0 + i for i in (10, 11, 12)}
        arg, result, sp, link = 10, 10, rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_RA
        pc = rv.UC_RISCV_REG_PC

    def word(x, w):
        if arch == "riscv64" and w == 32:
            x = ((x & 0xffffffff) ^ 0x80000000) - 0x80000000
        return x & MASK

    def read(loc):
        if loc < 32:
            return cpu.reg_read(regs[loc])
        return int.from_bytes(cpu.mem_read(STACK + (loc - 32) * 8, 8), "little")

    def write(loc, value):
        if loc < 32:
            cpu.reg_write(regs[loc], value)
        else:
            cpu.mem_write(STACK + (loc - 32) * 8, struct.pack("<Q", value))

    # The current allocator cannot overwrite a distinct right operand.
    locations = [(a, b, d) for a, b, d in product(regs, repeat=3) if d != b or a == b]
    locations += [(32, 33, 34), (arg, 33, arg), (32, arg, 34), (32, 32, 32)]
    if implicit_pair:
        locations += [(32, 33, 32), (32, 33, arg), (32, arg, 32)]
    cases = [(35, w, a, b, d, op) for w, op in product((32, 64), ops)
             for a, b, d in locations]
    cases += [(31, w, op, swap, 0, n) for w, op, swap, n
              in product((32, 64), ops, (0, 1), COUNTS)]
    if arch == "x86_64" and ops == HIGH:
        # Overlap either input with either output, including squares,
        # exchanged halves, and reversed operands for the high product.
        pair_regs = (0, 2, 7, 9)
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        cases += [(36, w, a, b, high, op + 100 + swap + 1000 * low)
                  for w, op, swap in product((32, 64), HIGH, (0, 200))
                  for a, b, low, high in product(pair_regs, repeat=4) if low != high]
        # Exercise one or both spills, recycled slots, and the transition
        # to a 32-bit stack displacement after saving RAX and RDX.
        spills = ((32, 33, 32, 33), (32, 32, 46, 47), (2, 33, 0, 32),
                  (32, 0, 2, 33), (7, 2, 32, 0), (0, 7, 2, 32),
                  (32, 33, 0, 2), (32, 33, 2, 0), (7, 9, 0, 33))
        cases += [(36, w, a, b, high, op + 1000 * low)
                  for w, op in product((32, 64), HIGH)
                  for a, b, low, high in spills]
        # Check the free R11 path separately.
        cases += [(36, w, a, b, d, op + busy)
                  for w, op, busy in product((32, 64), HIGH, (0, 100))
                  for a, b, d in ((7, 6, 7), (7, 6, 2), (7, 2, 7), (2, 6, 1), (7, 7, 7))]
    if ops == UNARY:
        busy = 1
        if arch == "x86_64":
            regs.update({10: x86.UC_X86_REG_R10, 11: x86.UC_X86_REG_R11})
            busy = 10
        elif arch == "riscv64":
            regs.update({6: rv.UC_RISCV_REG_X6, 7: rv.UC_RISCV_REG_X7})
            busy = 6
        # Include a live temporary, in-place updates and actual spill slots.
        locs = [(arg, arg), (arg, busy), (busy, arg), (busy, busy),
                (32, 32), (32, 33), (32, arg), (arg, 32)]
        cases = [(37, w, a, 11 if busy == 10 and max(a, d) >= 32 else busy, d, op)
                 for w, op in product((32, 64), ops) for a, d in locs]
    if ops == CHECKED:
        cases = [(48, w, op, low, 0, n)
                 for w, op, low in product((32, 64), CHECKED, (0, 1))
                 for n in (0, 1, -1, 2, -3, -(1 << (w - 1)), (1 << (w - 1)) - 1)]
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "shifts"
        path.write_bytes(b"".join(struct.pack("<5Bq", *case) for case in cases))
        data = subprocess.check_output(["target/test-encode", arch, path])

    cpu.mem_map(CODE, 0x70000)
    cpu.mem_map(STACK - 4096, 12288)
    stride = 256 if ops == UNARY else 128
    pos = runs = 0
    for i, case in enumerate(cases):
        kind, w, a, b, dst, n = case
        if kind == 36:
            regs[11] = x86.UC_X86_REG_R11
        prefix = 2 if kind == 48 else 1
        length = int.from_bytes(data[pos:pos + prefix], "little")
        pos += prefix
        code = data[pos:pos + length]
        pos += length
        assert 0 < length < stride, (arch, case)
        start = CODE + i * stride
        cpu.mem_write(start, code)
        inputs = [(VALUES[j % len(VALUES)], c) for j, c in enumerate(COUNTS)]
        if kind == 36:
            low = n // 1000
            instructions = [ins.mnemonic for ins in decoder.disasm(code, 0)]
            assert sum(i in ("mul", "imul") for i in instructions) == 1, (case, instructions)
            if n < 100 and b < 32:
                assert "push" not in instructions and "pop" not in instructions, (case, instructions)
        if implicit_pair:
            minimum = -(1 << (w - 1))
            inputs += [(minimum, -1), (minimum, 0), (minimum, 1), (minimum, 3),
                       (minimum, minimum), (-7, 3), (7, -3), (-7, -3), (0, 0), (-1, 0)]
        if ops == UNARY:
            inputs = [(x, 0) for x in (*VALUES, *COUNTS, *(1 << j for j in range(w)))]
        if kind == 48:
            sign = 1 << (w - 1)
            inputs = [(v, 0) for v in (0, 1, -1, 2, -2, sign - 1, sign, sign + 1,
                                      sign // 2 - 1, sign // 2, -sign // 2, -sign // 2 - 1)]
        for value, count in inputs:
            cpu.reg_write(sp, STACK)
            if kind == 37:
                op = n
                for loc in regs:
                    write(loc, 0xfeed000000000000 + loc)
                write(a, word(value, w))
                x, y = read(a), 0
                saved = {k: read(k) for k in (a, b) if k != dst}
                end = start + length
            elif kind in (35, 36):
                op = n % 100
                for loc in regs:
                    write(loc, 0xfeed000000000000 + loc)
                write(a, word(value, w))
                write(b, word(count, w))
                x, y = read(a), read(b)
                saved = {k: read(k) for k in regs if k != dst}
                if kind == 36:
                    saved.pop(low, None)
                    if (n // 100) % 2 == 0:
                        del saved[11]
                    for slot in (a, b):
                        if slot >= 32 and slot not in (low, dst):
                            saved[slot] = read(slot)
                end = start + length
            else:
                op, dst = a, result
                swap = kind == 31 and b
                value = count if swap else value
                write(arg, word(value, w))
                x, y = (n, value) if swap else (value, n)
                saved = {}
                end = STOP
                if link is None:
                    cpu.mem_write(STACK, struct.pack("<Q", STOP))
                else:
                    cpu.reg_write(link, STOP)
            cpu.emu_start(start, end, count=320 if kind == 37 else 32)
            if kind == 48:
                lower = -sign if op < 3 else 0
                upper = lower + (1 << w)
                x, y = ((v - lower) % (1 << w) + lower for v in (x, y))
                exact = (x + y, x - y, x * y)[op % 3]
                want = word(exact % (1 << w), w) if b else int(not lower <= exact < upper)
            else:
                want = word(expected(op, w, x, y), w)
            mask = MASK if arch == "riscv64" else (1 << w) - 1
            if kind == 36:
                assert read(low) & mask == (x * y) & mask, (case, x, y, code.hex())
            assert read(dst) & mask == want, (arch, case, x, y, read(dst), want, code.hex())
            assert cpu.reg_read(pc) == end and cpu.reg_read(sp) == STACK + 8 * (
                kind in (31, 48) and link is None), (arch, case)
            assert all(read(k) == v for k, v in saved.items()), (arch, case, saved, code.hex())
            runs += 1
    assert pos == len(data)
    name = {CHECKED: "checked arithmetic", UNARY: "unary", DIVISIONS: "division",
            HIGH: "high product", SHIFTS: "shift and rotation"}
    print(arch, runs, name[ops], "executions passed")


for target in ("x86_64", "aarch64", "riscv64"):
    check(target, UNARY)
    check(target, SHIFTS)
    check(target, DIVISIONS)
    check(target, HIGH)
    check(target, CHECKED)
