"""Compare native emitter output to independent assembly expectations."""
import functools
from itertools import product
from pathlib import Path
import re
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import arm64_const as arm64, x86_const as x86

BASE = 1 << 32
MASK = (1 << 64) - 1
X86 = {
    8: "al cl dl bl spl bpl sil dil".split(),
    16: "ax cx dx bx sp bp si di".split(),
    32: "eax ecx edx ebx esp ebp esi edi".split(),
    64: "rax rcx rdx rbx rsp rbp rsi rdi".split(),
}
SIZES = {8: "byte", 16: "word", 32: "dword", 64: "qword"}
CONSTANTS = [
    -(1 << 63), -(1 << 31) - 1, -(1 << 31), -65537, -65536, -129, -128,
    -2, -1, 0, 1, 127, 128, 65535, 65536, (1 << 31) - 1, 1 << 31,
    (1 << 32) - 1, 1 << 32, 1 << 48, 0x1234000056780000,
    0x123456789abcdef0, 0x1234ffff, 0xabcdffff, 0xffff0000, 0xffff0001, (1 << 63) - 1, -0x100000001, -0x1000000000001,
    -0x123400005679, 0x7fff0000ffff0000, -0x123456789abcdef0,
]


def xreg(i, bits=64):
    if i < 8:
        return X86[bits][i]
    return f"r{i}" + {8: "b", 16: "w", 32: "d", 64: ""}[bits]


def areg(i, bits=64):
    return ("x" if bits == 64 else "w") + str(i)


def cases(arm):
    regs = range(18) if arm else (0, 1, 2, 6, 7, 8, 9, 10, 11)
    for w in (32, 64):
        for d, n in product(regs, CONSTANTS):
            yield 0, w, 0, 0, d, n
        for op, a, b, d in product(range(1, 10), regs, regs, regs):
            if not arm and op == 2 and d == b and a != b and 11 in (a, b):
                continue  # SUB reserves R11 to save the aliased right input
            yield op, w, a, b, d, 0
        # Include future x86 callee-saved bases, SIB and forced disp8 forms.
        bases = regs if arm else range(16)
        for op, a, d in product(range(13, 21), bases, bases):
            yield op, w, a, d, d, 0
    for op, a, d in product(range(10, 13), regs, regs):
        yield op, 64 if op == 10 else 32, a, 0, d, 0
    call_regs = range(16) if arm else regs
    for a, d in product(call_regs, call_regs):
        yield 21, 64, a, 0, d, 0
    if not arm:
        for op, size in product((22, 23), (2040, 2048, 4096, 6144, 6160, 65536, 98304)):
            yield op, 64, 0, 0, 0, size
        for op, r, slot in product((24, 25), regs, (8192, 12287)):
            yield op, 64, r, 0, 0, slot
    for op, size in product((22, 23), (0, 16, 112, 128, 144, 4080)):
        yield op, 64, 0, 0, 0, size
    if arm:
        for op, size in product((22, 23), (2032, 2048, 2064, 4096, 6144, 14336, 65536, 98304)):
            yield op, 64, 0, 0, 0, size
    stack_regs = [*regs, 30] if arm else regs
    for op, r, slot in product((24, 25), stack_regs, (0, 1, 14, 15, 16, 17, 509, 4095)):
        yield op, 64, r, 0, 0, slot
    limits = (-134217728, 134217724) if arm else (-2147483648, 2147483647)
    for n in (*limits, -4, 0, 4):
        for a in regs:
            yield 26, 32, a, 0, 0, n
        yield 27, 32, 0, 0, 0, n
    for depth, op in product(range(6), range(9)):
        yield 28, 64, depth, op, 0, 0
    for kind, depth in product((29, 30), range(6)):
        yield kind, 64, depth, 0, 0, 0

    limits = [-(1 << 63), -2147483649, -2147483648, -16777216, -16773120, -4097, -4096,
              -4095, -129, -128, -1, 0, 1, 127, 128, 4095, 4096, 4097, 16773120, 16777216,
              2147483647, 2147483648, 0xffffffff, (1 << 63) - 1,
              # Masks, rotated and repeated runs, and factors next to powers of two.
              2, 3, 5, 9, 17, 33, 255, 256, 1025, 65535, 65536, 0xffff00, 0x55555555,
              -0x55555556, 0x0f0f0f0f, 0x7e7e7e7e, 0x80000001, 0x5555555555555555,
              0xff00ff00ff00ff, 0xffffffff0000, 0x10001, 0x12345678, -256, -65536,
              -4294967296, -(1 << 62), -9223372036854775807]
    for w, op, left, n in product((32, 64), range(1, 10), (0, 1), limits):
        yield 31, w, op, left, 0, n


# Forms that need neither a copy nor an immediate field.
SHORT_X86 = {(3, 3): "lea {a}, [rdi + rdi*2]", (3, 5): "lea {a}, [rdi + rdi*4]",
             (3, 9): "lea {a}, [rdi + rdi*8]", (4, 255): "movzx eax, dil",
             (4, 65535): "movzx eax, di", (4, 0xffffffff): "mov eax, edi"}


@functools.cache
def arm_masks(bits):
    """Every value of a logical immediate, straight from its definition."""
    found = set()
    size = 2
    while size <= bits:
        for ones in range(1, size):
            run = (1 << ones) - 1
            for turn in range(size):
                element = (run >> turn | run << (size - turn)) & ((1 << size) - 1)
                found.add(sum(element << at for at in range(0, bits, size)))
        size *= 2
    return found


def check_immediate(arm, cpu, pc, code, instructions, case):
    _, bits, op, left, _, n = case
    mask = (1 << bits) - 1
    sign = 1 << (bits - 1)
    k = n & mask
    signed = (k ^ sign) - sign
    negated = op == 2 and left and k == 0
    possible = not left or op in (1, 3, 4, 5, 6, 7) or negated
    if arm:
        if op == 3:
            possible &= 2 < signed <= (1 << 30) + 1 and signed - 1 & signed - 2 == 0
        elif op in (4, 5, 6):
            possible &= k in arm_masks(bits) or op == 6 and k == mask
        else:
            possible &= abs(signed) < 4096 or signed % 4096 == 0 and abs(signed // 4096) < 4096
        # Without an immediate form the literal first goes to a register.
        folded = not instructions[0].startswith(("mov ", "movk"))
        arg = result = arm64.UC_ARM64_REG_X0
    else:
        limit = 1 << 32 if op == 4 else 1 << 31
        possible &= -(1 << 31) <= signed < limit
        short = SHORT_X86.get((op, signed if op == 3 else k))
        cleared = op >= 7 and instructions[0] == "xor eax, eax"
        copied = instructions[0] in ("mov eax, edi", "mov rax, rdi")
        mnemonic = instructions[int(copied or cleared)].split()[0]
        folded = mnemonic in ("add", "sub", "imul", "and", "or", "xor", "cmp", "lea", "test",
                              "neg", "movzx") or possible and op == 4 and k == 0xffffffff
        if k == 0 and not possible:
            folded = instructions[0] != "xor eax, eax"
        elif negated or op >= 7 and k == 0:
            if mnemonic != ("neg" if negated else "test"):
                raise AssertionError((case, "zero", instructions))
        elif short:
            if instructions[:-1] != [short.format(a="rax" if bits == 64 else "eax")]:
                raise AssertionError((case, short, instructions))
        elif mnemonic == "lea":
            displacement = -signed if op == 2 else signed
            size = 0 if displacement == 0 else 1 if -128 <= displacement < 128 else 4
            if op not in (1, 2) or len(code) != (4 if bits == 64 else 3) + size:
                raise AssertionError((case, "lea size", code.hex()))
        elif folded:
            short = -128 <= signed <= 127
            expected_opcode = (0x6b if short else 0x69) if op == 3 else (0x83 if short else 0x81)
            # A mask that fits 32 bits needs no wide operation.
            prefix = bits == 64 and not (op == 4 and signed >= 0)
            start = 3 if instructions[0] == "mov rax, rdi" else 2 if copied or cleared else 0
            if code[start + prefix] != expected_opcode:
                raise AssertionError((case, "immediate size", code.hex()))
        arg, result = x86.UC_X86_REG_RDI, x86.UC_X86_REG_RAX
    if possible != folded or instructions[-1] != "ret":
        raise AssertionError((case, possible, instructions))
    cpu.mem_write(pc, code)
    for x in (0, mask, sign, sign - 1, k, (k + 1) & mask, (k - 1) & mask):
        a, b = (k, x) if left else (x, k)
        want = (a + b, a - b, a * b, a & b, a | b, a ^ b, a == b,
                (a ^ sign) < (b ^ sign), a < b)[op - 1] & mask
        cpu.reg_write(arg, x | (MASK ^ mask))
        # Stop just before the return, with the result in its ABI register.
        cpu.emu_start(pc, pc + len(code) - (4 if arm else 1), count=16)
        actual = cpu.reg_read(result) & (0xffffffff if op >= 7 else mask)
        if actual != want:
            raise AssertionError((case, instructions, x, want, actual))


def arithmetic(arm, op, w, a, b, d, postfix=False):
    reg = areg if arm else xreg
    x, y, z = reg(a, w), reg(b, w), reg(d, w)
    if op >= 7:
        if arm:
            cc = ("eq", "lt", "lo")[op - 7]
            return [f"cmp {x}, {y}", f"cset {areg(d, 64 if postfix else 32)}, {cc}"]
        cc = ("e", "l", "b")[op - 7]
        low = xreg(d, 8)
        if d not in (a, b) and not postfix:
            return [f"xor {xreg(d, 32)}, {xreg(d, 32)}", f"cmp {x}, {y}", f"set{cc} {low}"]
        return [f"cmp {x}, {y}", f"set{cc} {low}",
                f"movzx {xreg(d, 64 if postfix else 32)}, {low}"]
    if arm:
        mnemonic = "add sub mul and orr eor".split()[op - 1]
        return [f"{mnemonic} {z}, {x}, {y}"]
    if op == 1 and d != a:
        return [f"lea {z}, [{xreg(a)} + {xreg(b)}]"]
    mnemonic = "add sub imul and or xor".split()[op - 1]
    if d == b and a != b:
        if op == 2:
            tmp = xreg(11, w)
            return [f"mov {tmp}, {y}", f"mov {z}, {x}", f"sub {z}, {tmp}"]
        return [f"{mnemonic} {z}, {x}"]
    return ([] if a == d else [f"mov {z}, {x}"]) + [f"{mnemonic} {z}, {y}"]


def postfix(arm, kind, depth, op):
    slots = list(range(2, 9)) if arm else [0, 1, 2, 8, 9, 10, 11]
    reg = areg if arm else xreg
    lhs, rhs = ("x0", "x1") if arm else ("rdi", "rsi")
    seq = [f"mov {reg(r)}, {lhs}" for r in slots[:depth + 1]]
    top, tmp = slots[depth:depth + 2]
    if kind == 28:
        seq.append(f"mov {reg(tmp)}, {rhs}")
        seq += arithmetic(arm, op + 1, 64, top, tmp, top, True)
    else:
        head = BASE + len(seq) * (4 if arm else 3)
        seq.append(f"mov {reg(tmp)}, {reg(top)}")
        if arm:
            if kind == 29:
                seq.extend([f"cbz {reg(tmp)}, {head + 12}", f"b {head}"])
            else:
                seq.extend([f"cbnz {reg(tmp)}, {head + 12}", f"b {head + 16}", f"b {head + 16}"])
        else:
            seq.append(f"test {reg(tmp)}, {reg(tmp)}")
            if kind == 29:
                seq.append(f"jne {head}")
            else:
                seq.extend([f"je {head + 17}", f"jmp {head + 17}"])
    for i in reversed(range(depth)):
        seq += arithmetic(arm, 1, 64, slots[i], slots[i + 1], slots[i])
    return seq + (["mov x0, x2", "ret"] if arm else ["ret"])


def expected(arm, op, w, a, b, d, n):
    reg = areg if arm else xreg
    if op == 0:
        value = n if w == 64 else n & 0xffffffff
        if not arm:
            if value == 0:
                return [f"xor {reg(d, 32)}, {reg(d, 32)}"]
            if 0 <= value < BASE:
                return [f"mov {reg(d, 32)}, {value}"]
            mnemonic = "mov" if -(1 << 31) <= value < 0 else "movabs"
            return [f"{mnemonic} {reg(d)}, {value & MASK}"]
        # Enumerate both possible starting patterns and expect a shortest
        # construction. Capstone renders MOVZ/MOVN as signed MOV aliases.
        choices = []
        for pattern in (0, -1):
            changes = [shift for shift in range(0, 64, 16)
                       if ((value ^ pattern) >> shift) & 65535]
            first = changes[0] if changes else 0
            initial = (pattern ^ ((value ^ pattern) & (65535 << first))) & MASK
            if initial >= 1 << 63:
                initial -= 1 << 64
            seq = [f"mov {reg(d)}, {initial}"]
            for shift in changes[1:]:
                seq.append(f"movk {reg(d)}, {(value >> shift) & 65535}, lsl {shift}")
            choices.append(seq)
        if 0 <= value < BASE and (value >> 16 == 65535 or value & 65535 == 65535):
            signed = value if value < 1 << 31 else value - BASE
            choices.append([f"mov {reg(d, 32)}, {signed}"])
        return min(choices, key=len)
    if op <= 9:
        return arithmetic(arm, op, w, a, b, d)
    if op <= 11:
        if op == 10 and a == d:
            return []
        return [f"mov {reg(d, 32)}, {reg(a, 32)}"]
    if op == 12:
        mnemonic = "sxtw" if arm else "movsxd"
        return [f"{mnemonic} {reg(d)}, {reg(a, 32)}"]
    if op <= 20:
        size = (w, 8, 16, 8, 16, w, 8, 16)[op - 13]
        address = f"[{reg(a)}]"
        if arm:
            mnemonic = "ldr ldrb ldrh ldrsb ldrsh str strb strh".split()[op - 13]
            bits = 32 if op in (14, 15, 19, 20) else w
            return [f"{mnemonic} {reg(d, bits)}, {address}"]
        mem = f"{SIZES[size]} ptr {address}"
        if op >= 18:
            return [f"mov {mem}, {reg(b, size)}"]
        mnemonic = "mov movzx movzx movsx movsx".split()[op - 13]
        return [f"{mnemonic} {reg(d, w)}, {mem}"]
    if op == 21:
        move = [f"mov {reg(d)}, {reg(0)}"] if d else []
        if arm:
            return ["sub sp, sp, 16", "str x30, [sp]", f"mov x16, x{a}",
                    "blr x16", *move, "ldr x30, [sp]", "add sp, sp, 16"]
        pointer = [] if a == 11 else [f"mov r11, {reg(a)}"]
        return ["sub rsp, 8", *pointer, "call r11", *move, "add rsp, 8"]
    if op <= 23:
        operation = "sub" if op == 22 else "add"
        operands = "sp, sp" if arm else "rsp"
        if not arm and op == 22 and n >= 2048:
            # The previous RSP adjustment may already be half a page.
            depths = [*range(2048, n, 4096), n]
            return [*(f"test dword ptr [rsp - {d}], eax" for d in depths), f"sub rsp, {n}"]
        return [f"{operation} {operands}, {n}"] if n else []
    if op <= 25:
        if arm:
            mem = f"[sp, {n * 8}]" if n else "[sp]"
            return [f"{'str' if op == 24 else 'ldr'} {reg(a)}, {mem}"]
        mem = "qword ptr " + (f"[rsp + {n * 8}]" if n else "[rsp]")
        return [f"mov {mem}, {reg(a)}" if op == 24 else f"mov {reg(a)}, {mem}"]
    if op == 26:
        if arm:
            return [f"cbnz w{a}, {BASE + 8}", f"b {BASE + 4 + n}"]
        return [f"test {reg(a, 32)}, {reg(a, 32)}", f"je {BASE + (8 if a < 8 else 9) + n}"]
    if op == 27:
        return [f"b {BASE + n}" if arm else f"jmp {BASE + 5 + n}"]
    return postfix(arm, op, a, b)


def check_arm_frame(code, op, size):
    # Observe each dynamic probe, including every iteration of the loop.
    cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
    cpu.mem_map(BASE, 4096)
    cpu.mem_write(BASE, code)
    top = 0x40000
    cpu.mem_map(0x20000, 0x20000)
    cpu.reg_write(arm64.UC_ARM64_REG_SP, top if op == 22 else top - size)
    writes = []
    cpu.hook_add(u.UC_HOOK_MEM_WRITE,
                 lambda _, access, addr, width, value, data: writes.append(top - addr))
    cpu.emu_start(BASE, BASE + len(code), count=256)
    assert cpu.reg_read(arm64.UC_ARM64_REG_PC) == BASE + len(code)
    assert cpu.reg_read(arm64.UC_ARM64_REG_SP) == (top - size if op == 22 else top)
    if op == 22:
        assert writes and writes[0] <= 2048 and writes[-1] == size, (size, writes)
        assert all(0 < b - a <= 4096 for a, b in zip([0] + writes, writes)), writes
    else:
        assert not writes, writes


def check(arch):
    arm = arch == "aarch64"
    decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM) if arm else cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
    cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM) if arm else u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
    cpu.mem_map(0x10000, 0x40000)
    pc = 0x10000
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "requests"
        path.write_bytes(b"".join(struct.pack("<5Bq", *case) for case in cases(arm)))
        data = subprocess.check_output(["target/test-encode", arch, path])
    pos = 0
    count = 0
    for case in cases(arm):
        length = data[pos]
        code = data[pos + 1:pos + 1 + length]
        pos += 1 + length
        actual = []
        consumed = 0
        for _, size, mnemonic, operands in decoder.disasm_lite(code, BASE):
            consumed += size
            operands = re.sub(r"0x[0-9a-f]+", lambda m: str(int(m[0], 16)), operands.replace("#", ""))
            actual.append(f"{mnemonic} {operands}".strip())
        if case[0] == 31:
            if not actual or length != consumed:
                raise AssertionError((case, code.hex()))
            check_immediate(arm, cpu, pc, code, actual, case)
            pc += 64
            count += 1
            continue
        if arm and case[0] in (22, 23) and case[-1] >= 2048:
            assert actual and length == consumed
            check_arm_frame(code, case[0], case[-1])
            count += 1
            continue
        want = expected(arm, *case)
        if length != consumed or actual != want:
            raise AssertionError((arch, case, code.hex(), want, actual))
        op, w, lhs, rhs, dst, n = case
        if not arm and 1 <= op <= 6 and dst == rhs and lhs != rhs:
            # Promoting a reused spill slot can put the result in the
            # right input's register. Check both operand order and width.
            x, y = 0xa579def123456789, 0x9182736455463728
            left = getattr(x86, "UC_X86_REG_" + xreg(lhs).upper())
            right = getattr(x86, "UC_X86_REG_" + xreg(rhs).upper())
            cpu.reg_write(left, x)
            cpu.reg_write(right, y)
            cpu.mem_write(pc, code)
            cpu.emu_start(pc, pc + length, count=4)
            value = (x + y, x - y, x * y, x & y, x | y, x ^ y)[op - 1] & ((1 << w) - 1)
            if cpu.reg_read(right) != value or cpu.reg_read(left) != x:
                raise AssertionError((arch, case, code.hex(), value, cpu.reg_read(right)))
            pc += 32
        if op == 0:
            reg = (getattr(arm64, f"UC_ARM64_REG_X{dst}") if arm else
                   getattr(x86, "UC_X86_REG_" + xreg(dst).upper()))
            value = n & ((1 << w) - 1)
            cpu.reg_write(reg, value ^ MASK)
            cpu.mem_write(pc, code)
            cpu.emu_start(pc, pc + length, count=4)
            if cpu.reg_read(reg) != value:
                raise AssertionError((arch, case, code.hex(), value, cpu.reg_read(reg)))
            pc += 32
        if not arm and op in (22, 23, 24, 25):
            if op < 24:
                shortest = 0 if n == 0 else 4 if n < 128 else 7
                if op == 22 and n >= 2048:
                    shortest += 7 * (len(want) - 1)
            else:
                shortest = 4 if n == 0 else 5 if n < 16 else 8
            if length != shortest:
                raise AssertionError((arch, case, length, shortest))
        count += 1
    if pos != len(data):
        raise AssertionError("extra sequences")
    print(arch, count, "encoding cases passed")


check("x86_64")
check("aarch64")
