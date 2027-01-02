"""Compare Armature's native output to the integer interpreter in cases.py."""
import argparse
import copy
from pathlib import Path
import struct
import subprocess
import tempfile

import capstone as cs
import unicorn as u
from unicorn import riscv_const as rv, arm64_const as arm, x86_const as x86

from cases import (Block, CALLBACK, COMPARISONS, DATA, DIVISIONS, HIGH_PRODUCTS, SHIFTS,
                   combine, decode, encode, generate, inputs, interpret)

BASE, STOP, TOP = 0x10000, 0x20000, 0x60000
TARGETS = ("x86_64", "aarch64", "riscv64", "x86_64-windows", "x86_64-macos", "aarch64-macos")


def execute(target, code, params, memory, traffic=None, reads=None):
    arch, _, system = target.partition("-")
    home = 0  # Room for the register arguments below the stacked ones.
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        regs = [x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RDX,
                x86.UC_X86_REG_RCX, x86.UC_X86_REG_R8, x86.UC_X86_REG_R9]
        result = x86.UC_X86_REG_RAX
        preserved = [getattr(x86, "UC_X86_REG_" + r)
                     for r in ("RBX", "RBP", "R12", "R13", "R14", "R15")]
        clobbers = regs + [result, x86.UC_X86_REG_R10, x86.UC_X86_REG_R11]
        if system == "windows":
            preserved += regs[:2]
            regs = [regs[i] for i in (3, 2, 4, 5)]
            clobbers, home = clobbers[2:], 32
        sp, pc = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
        ret, pushed = b"\xc3", 8
    elif arch == "riscv64":
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        regs = [rv.UC_RISCV_REG_A0 + i for i in range(8)]
        preserved = [getattr(rv, f"UC_RISCV_REG_S{i}") for i in range(12)]
        clobbers = regs + [getattr(rv, f"UC_RISCV_REG_T{i}") for i in range(7)]
        result = regs[0]
        sp, pc = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
        ret, pushed = struct.pack("<I", 0x8067), 0
    else:
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        # X18 belongs to the system on macOS.
        preserved = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(18 if system else 19, 30)]
        clobbers = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(18)]
        regs = clobbers[:8]
        result = regs[0]
        sp, pc = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
        ret, pushed = struct.pack("<I", 0xd65f03c0), 0

    cpu.mem_map(BASE, STOP - BASE + 4096, u.UC_PROT_READ | u.UC_PROT_EXEC)
    cpu.mem_map(CALLBACK, 4096, u.UC_PROT_READ | u.UC_PROT_EXEC)
    cpu.mem_map(DATA, 4096, u.UC_PROT_READ | u.UC_PROT_WRITE)
    cpu.mem_map(TOP - 16384, 16384 + 4096, u.UC_PROT_READ | u.UC_PROT_WRITE)
    cpu.mem_write(BASE, code)
    cpu.mem_write(CALLBACK, ret)
    cpu.mem_write(DATA, struct.pack("<Q", memory))
    for reg, value in zip(regs, params):
        cpu.reg_write(reg, value)
    for i, value in enumerate(params[len(regs):]):
        cpu.mem_write(TOP + home + 8 * i, struct.pack("<Q", value))
    for reg in preserved:
        cpu.reg_write(reg, 0x1234000000000000 + reg)
    if traffic is not None:
        def count_stack(uc, access, addr, size, value, data):
            traffic.append(addr)
        cpu.hook_add(u.UC_HOOK_MEM_READ | u.UC_HOOK_MEM_WRITE, count_stack,
                     begin=TOP - 16384, end=TOP - 1)
    if reads is not None:
        def count_read(uc, access, addr, size, value, data):
            reads.append((addr, size))
        cpu.hook_add(u.UC_HOOK_MEM_READ, count_read, begin=DATA, end=DATA + 4095)
    cpu.reg_write(sp, TOP - pushed)
    if pushed:
        cpu.mem_write(TOP - pushed, struct.pack("<Q", STOP))
    else:
        cpu.reg_write(rv.UC_RISCV_REG_RA if arch == "riscv64" else arm.UC_ARM64_REG_LR, STOP)
    events = []

    def store(uc, access, addr, size, value, data):
        if addr != DATA or size not in (4, 8):
            raise ValueError("out-of-bounds store")
        events.append(("store", size * 8, value & ((1 << (size * 8)) - 1)))

    cpu.hook_add(u.UC_HOOK_MEM_WRITE, store, begin=DATA, end=DATA + 4095)

    def callback(uc, address, length, data):
        stack = uc.reg_read(sp) + pushed
        if stack % 16:
            raise ValueError("misaligned call")
        values = [uc.reg_read(reg) for reg in regs]
        for i in range(10 - len(regs)):
            values.append(int.from_bytes(uc.mem_read(stack + home + i * 8, 8), "little"))
        events.append(("call", values))
        uc.mem_write(stack, b"\xa5" * home)
        for reg in clobbers:
            uc.reg_write(reg, 0xdeadbeefdeadbeef)
        uc.reg_write(result, combine(values))

    cpu.hook_add(u.UC_HOOK_CODE, callback, begin=CALLBACK, end=CALLBACK)
    cpu.emu_start(BASE, STOP, count=50000)
    if cpu.reg_read(pc) != STOP or cpu.reg_read(sp) != TOP:
        raise ValueError("return or stack pointer")
    for reg in preserved:
        if cpu.reg_read(reg) != 0x1234000000000000 + reg:
            raise ValueError(f"callee-saved register {reg} not restored")
    return cpu.reg_read(result), int.from_bytes(cpu.mem_read(DATA, 8), "little"), events


def break_swap(target, code):
    arch = target.partition("-")[0]
    # The false edge swaps the two arguments through scratch. On Windows
    # it moves one of them straight into the result register.
    # Delete one register move, leaving all branch displacements intact.
    if arch == "x86_64":
        decoder = cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64)
        nop = b"\x90"
    elif arch == "riscv64":
        decoder = cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64)
        nop = struct.pack("<I", 0x13)
    else:
        decoder = cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM)
        nop = struct.pack("<I", 0xd503201f)
    scratch = "rax" if target == "x86_64-windows" else {"x86_64": "r11", "aarch64": "x16", "riscv64": "t0"}[arch]
    first = next((ins for ins in decoder.disasm(code, 0)
                  if ins.mnemonic in ("mov", "mv") and ins.op_str.startswith(scratch + ",")), None)
    if first is None:
        return code  # Reduction may remove the swap and therefore the failure.
    return code[:first.address] + nop * (first.size // len(nop)) + code[first.address + first.size:]


def check(arch, blocks, args, path, mutate=False):
    expected = interpret(blocks, *args)
    path.write_text(encode(blocks))
    for flags in ([], ["--prune"]):
        failure = check_variant(arch, path, args, expected, mutate, flags)
        if failure:
            kind, detail = failure
            return kind, f"{flags}: {detail}"
    return None


def check_variant(arch, path, args, expected, mutate, flags):
    try:
        offset = DATA - args[0][2]
        run = subprocess.run(["target/test-compile", arch, path, str(offset), *flags],
                             capture_output=True, timeout=10)
    except subprocess.TimeoutExpired:
        return "timeout", "compiler exceeded 10 seconds"
    if run.returncode:
        stderr = run.stderr.decode(errors="replace")
        label = "allocation" if "symbolic check failed" in stderr else "compile"
        return label, stderr
    try:
        code = break_swap(arch, run.stdout) if mutate else run.stdout
        actual = execute(arch, code, *args)
    except (u.UcError, ValueError) as error:
        return "execution", str(error)
    for label, want, got in zip(("result", "memory", "effects"), expected, actual):
        if want != got:
            return label, f"expected {want}, got {got}"
    return None


def reductions(blocks):
    # Intermediate stages have identical signatures. Redirect incoming
    # edges to the next stage and renumber the remaining destinations.
    for index in range(1, len(blocks) - 1):
        if blocks[index].params != blocks[index + 1].params:
            continue
        smaller = copy.deepcopy(blocks)
        del smaller[index]
        for b in smaller:
            b.edges = [(dest - (dest > index), args) for dest, args in b.edges]
        yield smaller
    for index, block in enumerate(blocks):
        for i in reversed(range(len(block.nodes))):
            old = block.params + i
            replace = next((v for v in range(old) if block.width(v) == block.width(old)), None)
            if replace is None:
                continue

            def remap(v):
                return replace if v == old else v - (v > old)

            b = copy.deepcopy(block)
            del b.nodes[i]
            b.nodes = [(op, w, args if op == "const" else tuple(map(remap, args)))
                       for op, w, args in b.nodes]
            b.value = remap(b.value)
            b.edges = [(dest, list(map(remap, args))) for dest, args in b.edges]
            yield blocks[:index] + [b] + blocks[index + 1:]


def shrink(arch, blocks, args, path, label, mutate=False):
    while True:
        for smaller in reductions(blocks):
            try:
                failure = check(arch, smaller, args, path, mutate)
            except ValueError:  # Reducing a loop can remove its termination condition.
                continue
            if failure and failure[0] == label:
                blocks = smaller
                break
        else:
            return blocks


def call_loop(arch, path):
    # The pointer, counter and two inputs remain live through the call.
    # A branch to block zero must skip the initial register saves.
    b = Block(5)
    reply = b.push("call", 64, *([0, 1, 2, 0, 1] * 2))
    one = b.push("const", 64, 1)
    left = b.push("sub", 64, 4, one)
    b.value = b.push("geu", 32, left, one)
    b.edges = [(0, [reply, 1, 2, 3, left]), (1, [reply])]
    graph = [b, Block(1)]
    path.write_text(encode(graph))
    code = subprocess.check_output(["target/test-compile", arch, path, "0"])
    counts = []
    for rounds in (1, 8):
        args, memory = inputs(0)
        args[4] = rounds
        traffic = []
        expected = interpret(graph, args, memory)
        if execute(arch, code, args, memory, traffic) != expected:
            raise RuntimeError(f"{arch} incorrect callback loop")
        counts.append(len(traffic))
    # Per call, four stack arguments and a pushed/popped return address
    # on x86, or two stack arguments and a saved/restored link register.
    # Windows passes six arguments on the stack. Framed code there and on
    # Apple arm64 has no preserved registers to use, so the four values that
    # stay live are stored and reloaded around every call.
    kept = 8 if arch in ("x86_64-windows", "aarch64-macos") else 0
    stacked = 6 if arch == "x86_64-windows" else 4 if arch.startswith("x86_64") else 2
    limit = stacked + 2 + kept
    if counts[1] - counts[0] > 7 * limit:
        raise RuntimeError(f"{arch} per-iteration stack traffic increased: {counts}")
    print(f"{arch} callback loop stack accesses for 1 and 8 iterations: {counts}")


def constants(arch, path):
    # Force both operands into scratch registers while the result spills.
    # AArch64 remainder also needs the dividend again after the multiply.
    for width in (32, 64):
        block = Block(5)
        live = [block.push("add", 64, 0, 1) for _ in range(22)]
        for op in ("rems", "remu", "divs", "mulhu", "mulhs", "sub", "shl", "rotl"):
            left = block.push("const", width, -0x123456789ab)
            right = block.push("const", width, 0x10000000f)
            result = block.push(op, width, left, right)
            if width == 32:
                result = block.push("sext", 64, result)
            live.append(result)
        narrow = block.push("const", 32, -1234567)
        live.append(block.push("zext", 64, narrow))
        # One physical arithmetic use after a call. Shared constants
        # needed for both the call and arithmetic must keep their home.
        delayed = block.push("const", 64, -0x123456789abcd)
        shared = block.push("const", 64, 0x111111111)
        acc = block.push("call", 64, *([shared, 0] * 5))
        for value in [shared, delayed, *live]:
            acc = block.push("xor", 64, acc, value)
            block.push("store", 64, acc)
        block.value = acc
        failure = check(arch, [block], inputs(width), path)
        if failure:
            raise RuntimeError(f"{arch} i{width} constants failed: {failure}")


def delayed_inputs(arch, path):
    # Reuse slots across three batches while four inputs wait. Exercise
    # both the external register save and internal edge placement.
    for width in (6, 16):
        body = Block(5)
        acc = 0
        for _ in range(3):
            batch = []
            for i in range(width):
                k = body.push("const", 64, i + 1)
                batch.append(body.push("add", 64, acc, k))
            for value in batch:
                acc = body.push("xor", 64, acc, value)
        for i in range(1, 5):
            acc = body.push("add", 64, acc, i)
        body.value = acc
        entry = Block(5, edges=[(1, [1, 0, 3, 4, 2])])
        for graph in ([body], [entry, body]):
            failure = check(arch, graph, inputs(width), path)
            if failure:
                raise RuntimeError(f"{arch} delayed inputs failed: {failure}")


def spill_join(arch, path):
    # The two arms disagree on spill homes at a join. Keep the inputs
    # live through a callback and record the full post-call permutation.
    entry = Block(5)
    words = [entry.push("add", 64, 0, entry.push("const", 64, i)) for i in range(40)]
    entry.value = entry.push("eq", 32, 4, entry.push("const", 64, 1))
    entry.edges = [(1, [*range(4), *words]), (2, [*range(4), *reversed(words)])]
    left, right, join = Block(44), Block(44), Block(44)
    left.edges = [(3, [*range(4), *range(7, 44), 4, 5, 6])]
    # Repeating a source must still initialize both destinations.
    right.edges = [(3, [*range(4), 43, 43, *range(4, 42)])]
    join.value = join.push("call", 64, *range(34, 44))
    for i in range(4, 44):
        join.push("store", 64, i)
    for seed in (0, 1):
        failure = check(arch, [entry, left, right, join], inputs(seed), path)
        if failure:
            raise RuntimeError(f"{arch} spill join seed {seed}: {failure}")


def wide_loop(arch, path):
    # Every pair swaps on each iteration. Record all words in order so
    # a lost slot cannot hide behind an order-independent checksum.
    start, body, done = Block(5), Block(34), Block(33)
    words = [start.push("const", 64, i + 17) for i in range(32)]
    start.edges = [(1, [4, *words, 2])]
    one = body.push("const", 64, 1)
    body.value = body.push("ltu", 32, 0, one)
    count = body.push("sub", 64, 0, one)
    swapped = [1 + (i ^ 1) for i in range(32)]
    # Parameter 2 of the final block is the memory pointer.
    body.edges = [(2, [1, 2, 33, *range(3, 33)]), (1, [count, *swapped, 33])]
    for i in range(33):
        if i != 2:
            done.push("store", 64, i)
    for seed in range(2):
        failure = check(arch, [start, body, done], inputs(seed), path)
        if failure:
            raise RuntimeError(f"{arch} wide loop failed: {failure}")


def constant_chain(arch, path):
    # Keep every intermediate live. Merging lets instruction selection
    # see the constant defined by the preceding block.
    blocks = [Block(5)]
    for i in range(1, 13):
        prev = blocks[-1]
        prev.edges = [(i, [prev.value, prev.push("const", 64, i)])]
        block = Block(2)
        block.value = block.push("sub", 64, 0, 1)
        blocks.append(block)
    failure = check(arch, blocks, inputs(0), path)
    if failure:
        raise RuntimeError(f"{arch} constant chain failed: {failure}")


def folded_arithmetic(arch, path):
    # Observe every operation separately. A checksum could hide two
    # different mistakes, particularly for quotient/remainder pairs.
    ops = ["add", "sub", "mul", "and", "or", "xor", *SHIFTS, *DIVISIONS, *HIGH_PRODUCTS]
    for width in (32, 64):
        sign = 1 << (width - 1)
        pairs = ((-sign, -1), (-sign, 0), (-sign, 1), (-sign, sign - 1),
                 (-1, -1), (-1, -sign), (-1, 3), (-1, sign - 1), (-1, 1),
                 (sign - 1, 1), (sign - 1, -3), (-7, 3), (7, -3), (-7, -3),
                 (-sign + 11, width), (-sign + 11, width + 1),
                 (-0x123456789abcdef, 0x234567891abcdef))
        for x, y in pairs:
            b = Block(5)
            left = b.push("const", width, x)
            right = b.push("const", width, y)
            for op in ops:
                result = b.push(op, width, left, right)
                b.push("store", width, result)
            b.value = b.push("sext", 64, result) if width == 32 else result
            failure = check(arch, [b], inputs(0), path)
            if failure:
                raise RuntimeError(f"{arch} folded {width} {x} {y}: {failure}")


def literal_divisions(arch, path):
    # Compile a group once and observe each quotient and remainder through
    # stores. Every bit position is exercised, including the sign bit.
    decoder = {
        "x86_64": cs.Cs(cs.CS_ARCH_X86, cs.CS_MODE_64),
        "aarch64": cs.Cs(cs.CS_ARCH_ARM64, cs.CS_MODE_ARM),
        "riscv64": cs.Cs(cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64),
    }[arch.partition("-")[0]]
    for width in (32, 64):
        sign = 1 << (width - 1)
        for start in range(0, width, 8):
            b = Block(5)
            x = b.push("trunc", 32, 0) if width == 32 else 0
            values = [0, -1, 1, -sign, sign - 1, -sign + 1, inputs(start)[0][0]]
            for bit in range(start, start + 8):
                power = 1 << bit
                values.extend((power - 1, -power + 1, -power - 1))
                for d in (power if power < sign else -sign, -power, 0):
                    # Exercise I32 constants with nonzero unused upper bits.
                    raw = d + (1 << 32) if width == 32 else d
                    rhs = b.push("const", width, raw)
                    for op in DIVISIONS:
                        if op.endswith("u") and -sign < d < 0:
                            continue
                        result = b.push(op, width, x, rhs)
                        b.push("store", width, result)
            b.value = b.push("sext", 64, result) if width == 32 else result
            path.write_text(encode([b]))
            code = subprocess.check_output(["target/test-compile", arch, path, "0", "--prune"])
            insns = list(decoder.disasm(code, 0))
            assert sum(i.size for i in insns) == len(code)
            assert not any("div" in i.mnemonic or i.mnemonic.startswith("rem") for i in insns)
            for value in values:
                args, memory = inputs(0)
                args[0] = value & ((1 << 64) - 1)
                expected = interpret([b], args, memory)
                actual = execute(arch, code, args, memory)
                assert actual == expected, (arch, width, start, value, actual, expected)


def constant_branches(arch, path):
    # Compare both target execution paths to the independent interpreter.
    # Both edges land in the same block but carry different values.
    for width in (32, 64):
        for op in COMPARISONS:
            for x, y in ((1 << (width - 1) if width == 32 else -(1 << 63), 1),
                         (0xffffffff if width == 32 else -1, -1), (0, -1)):
                entry = Block(5)
                left = entry.push("const", width, x)
                right = entry.push("const", width, y)
                entry.value = entry.push(op, 32, left, right)
                entry.push("store", 64, 0)
                entry.edges = [(1, [0]), (1, [1])]
                failure = check(arch, [entry, Block(1)], inputs(0), path)
                if failure:
                    raise RuntimeError(f"{arch} {width} {x} {op} {y}: {failure}")


def propagated_conditions(arch, path):
    # The second visit must reach the exit. Folding at the first visit
    # would leave an infinite loop. Keep stores on both iterations.
    entry = Block(5)
    one = entry.push("const", 64, 1)
    entry.edges = [(1, [one, 0, 2])]
    body = Block(3)
    zero = body.push("const", 64, 0)
    body.push("store", 64, 0)
    body.value = body.push("ne", 32, 0, zero)
    body.edges = [(1, [zero, 1, 2]), (2, [1])]
    failure = check(arch, [entry, body, Block(1)], inputs(0), path)
    if failure:
        raise RuntimeError(f"{arch} changing loop predicate: {failure}")

    # Two forwarding paths agree on the comparison operand. The data
    # argument is still selected at runtime. Exercise both paths.
    entry = Block(5)
    high = entry.push("const", 64, -1)
    entry.value = entry.push("eq", 32, 4, entry.push("const", 64, 1))
    entry.edges = [(1, [high, 0]), (2, [high, 1])]
    join = Block(2)
    join.value = join.push("gtu", 32, 0, join.push("const", 64, 1))
    join.edges = [(3, [1]), (3, [0])]
    blocks = [entry, Block(2, edges=[(2, [0, 1])]), join, Block(1)]
    for seed in (0, 1):
        failure = check(arch, blocks, inputs(seed), path)
        if failure:
            raise RuntimeError(f"{arch} partial join constants: {failure}")


def reused_products(arch, path):
    block = Block(5)
    a = block.push("mul", 64, 0, 1)
    b = block.push("mul", 64, 1, 0)
    block.value = block.push("add", 64, a, b)
    for seed in range(4):
        failure = check(arch, [block], inputs(seed), path)
        if failure:
            raise RuntimeError(f"{arch} repeated product: {failure}")
    command = ["target/test-compile", arch, path, "0"]
    plain = subprocess.check_output(command)
    optimized = subprocess.check_output([*command, "--prune"])
    single = Block(5)
    value = single.push("mul", 64, 0, 1)
    single.value = single.push("add", 64, value, value)
    path.write_text(encode([single]))
    if optimized != subprocess.check_output(command) or len(optimized) >= len(plain):
        raise RuntimeError(f"{arch} repeated product survived optimization")
    print(f"{arch} repeated product: {len(plain)} -> {len(optimized)} bytes")


def forwarded_diamond(arch, path):
    # The two permutations cancel. The optimized code should match a
    # straight subtraction, with no remaining comparison or edge copies.
    entry = Block(5)
    entry.value = entry.push("eq", 32, 4, entry.push("const", 64, 1))
    entry.edges = [(1, [1, 0]), (2, [0, 1])]
    swap = Block(2, edges=[(2, [1, 0])])
    done = Block(2)
    done.value = done.push("sub", 64, 0, 1)
    for seed in (0, 1):
        failure = check(arch, [entry, swap, done], inputs(seed), path)
        if failure:
            raise RuntimeError(f"{arch} forwarded diamond: {failure}")
    command = ["target/test-compile", arch, path, "0", "--prune"]
    optimized = subprocess.check_output(command)
    straight = Block(5)
    straight.value = straight.push("sub", 64, 0, 1)
    path.write_text(encode([straight]))
    if optimized != subprocess.check_output(command):
        raise RuntimeError(f"{arch} redundant diamond survived optimization")


def forwarded_load(arch, path):
    # Both arms write through parameter 2. First forward each stored value
    # to the join, then break the correspondence on just the false edge.
    entry = Block(5)
    entry.value = entry.push("eq", 32, 4, entry.push("const", 64, 1))
    entry.edges = [(1, [0, 1, 2]), (2, [0, 1, 2])]
    left = Block(3)
    stored = left.push("store", 64, 0)
    left.edges = [(3, [stored, 1, 2])]
    right = Block(3)
    right.push("store", 64, 1)
    done = Block(3)
    value = done.push("add", 64, 0, done.push("load", 64))
    done.value = done.push("xor", 64, value, 1)
    for args in ([1, 0, 2], [0, 1, 2]):
        right.edges = [(3, args)]
        for seed in (0, 1, 12, 13):
            failure = check(arch, [entry, left, right, done], inputs(seed), path)
            if failure:
                raise RuntimeError(f"{arch} forwarded load {args} seed {seed}: {failure}")


def shared_read(arch, path):
    # Both incoming paths pass the value in parameter 0. Only the left
    # path reads it from memory. The right path writes the replacement.
    entry = Block(5)
    entry.value = entry.push("eq", 32, 4, entry.push("const", 64, 1))
    entry.edges = [(1, [0, 1, 2]), (2, [0, 1, 2])]
    left = Block(3)
    loaded = left.push("load", 64)
    left.edges = [(3, [loaded, 0, 2])]
    right = Block(3)
    right.push("store", 64, 1)
    right.edges = [(3, [1, 0, 2])]
    done = Block(3)
    total = done.push("add", 64, 0, done.push("load", 64))
    done.value = done.push("xor", 64, total, 1)
    graph = [entry, left, right, done]
    path.write_text(encode(graph))
    for seed in (0, 1, 12, 13):
        args, memory = inputs(seed)
        expected = interpret(graph, args, memory)
        for flags in ([], ["--prune"]):
            code = subprocess.check_output(["target/test-compile", arch, path,
                                            str(DATA - args[2]), *flags])
            reads = []
            result = execute(arch, code, args, memory, reads=reads)
            count = int(args[4] == 1) + int(not flags)
            if result != expected or reads != [(DATA, 8)] * count:
                raise RuntimeError(f"{arch} shared read seed {seed} {flags}: {reads}, {result}")


def forwarded_loop(arch, path):
    # Entry and the backedge share a jump that swaps the two data words.
    # Check every store as well as the final subtraction on either parity.
    entry = Block(5, edges=[(1, [0, 1, 2, 4])])
    swap = Block(4, edges=[(2, [1, 0, 2, 3])])
    body = Block(4)
    body.push("store", 64, 0)
    one = body.push("const", 64, 1)
    count = body.push("sub", 64, 3, one)
    body.value = body.push("ltu", 32, one, 3)
    body.edges = [(1, [0, 1, 2, count]), (3, [0, 1])]
    done = Block(2)
    done.value = done.push("sub", 64, 0, 1)
    for seed in range(4):
        failure = check(arch, [entry, swap, body, done], inputs(seed), path)
        if failure:
            raise RuntimeError(f"{arch} forwarded loop: {failure}")


def dead_loop(arch, path):
    # The accumulator keeps its own previous value live locally, but no
    # observable operation ever consumes it, including after loop exit.
    entry = Block(5)
    count = entry.push("const", 64, 10)
    entry.edges = [(1, [0, count, 1])]
    body = Block(3)
    remaining = body.push("sub", 64, 1, body.push("const", 64, 1))
    acc = body.push("add", 64, 2, 0)
    body.value = body.push("ne", 32, remaining, body.push("const", 64, 0))
    body.edges = [(1, [0, remaining, acc]), (2, [0, acc])]
    failure = check(arch, [entry, body, Block(2)], inputs(0), path)
    if failure:
        raise RuntimeError(f"{arch} dead accumulator failed: {failure}")


def probe(arch, path):
    args = inputs(0)
    good = [Block(5, [("const", 64, (17,)), ("eq", 32, (0, 1))], 6,
                  [(1, [0, 1]), (1, [1, 0])]),
            Block(2, edges=[(2, [0, 1])]), Block(2, [("sub", 64, (0, 1))], 2)]
    if check(arch, good, args, path):
        raise RuntimeError(f"{arch} swap failed")
    failure = check(arch, good, args, path, mutate=True)
    if not failure or failure[0] != "result":
        raise RuntimeError(f"{arch} failed to detect broken swap")
    reduced = shrink(arch, good, args, path, "result", mutate=True)
    if len(reduced) != 2 or len(reduced[0].nodes) != 1 or decode(encode(reduced)) != reduced:
        raise RuntimeError(f"{arch} failed to reduce and replay the broken swap")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--count", type=int, default=48)
    parser.add_argument("--replay", type=Path, help="reduced case, use with its original --seed")
    parser.add_argument("--arch", choices=TARGETS, action="append", help="check only this target")
    parser.add_argument("--random-only", action="store_true", help="skip probes and fixed cases")
    parser.add_argument("--keep-going", action="store_true", help="list every failing seed")
    opts = parser.parse_args()
    if opts.replay:
        opts.count = 1
    if opts.count < 1:
        parser.error("count must be positive")
    targets, failed = opts.arch or TARGETS, 0
    with tempfile.TemporaryDirectory(dir="target") as tmp:
        path = Path(tmp) / "case.txt"
        for arch in () if opts.random_only else targets:
            probe(arch, path)
            constant_chain(arch, path)
            folded_arithmetic(arch, path)
            literal_divisions(arch, path)
            constant_branches(arch, path)
            propagated_conditions(arch, path)
            reused_products(arch, path)
            forwarded_diamond(arch, path)
            forwarded_load(arch, path)
            shared_read(arch, path)
            forwarded_loop(arch, path)
            dead_loop(arch, path)
            wide_loop(arch, path)
            spill_join(arch, path)
            delayed_inputs(arch, path)
            constants(arch, path)
            call_loop(arch, path)
        for seed in range(opts.seed, opts.seed + opts.count):
            blocks = decode(opts.replay.read_text()) if opts.replay else generate(seed)
            args = inputs(seed)
            for arch in targets:
                failure = check(arch, blocks, args, path)
                if failure:
                    failed += 1
                    label, reason = failure
                    print(f"{arch} seed {seed} {label}: {reason}", flush=True)
                    if opts.keep_going:
                        continue
                    reduced = blocks if label == "timeout" else shrink(arch, blocks, args, path, label)
                    out = Path(f"target/reduced-{arch}-{seed}.txt")
                    out.write_text(encode(reduced))
                    raise SystemExit(f"Replay with scripts/differential.sh --seed {seed} --replay {out}")
    if failed:
        raise SystemExit(f"{failed} failures")
    print(f"Seeds {opts.seed}..{opts.seed + opts.count - 1} passed on {', '.join(targets)}."
          + ("" if opts.random_only else " All broken swaps detected."))


if __name__ == "__main__":
    main()
