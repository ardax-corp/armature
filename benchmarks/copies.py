"""Conservative basic-block copy audit for the integer benchmark corpus."""
from collections import Counter
from pathlib import Path
import struct
import tempfile

import capstone as cs

from report import CASES, sample

TARGETS = {
    "x86_64": (cs.CS_ARCH_X86, cs.CS_MODE_64),
    "aarch64": (cs.CS_ARCH_ARM64, cs.CS_MODE_ARM),
    "riscv64": (cs.CS_ARCH_RISCV, cs.CS_MODE_RISCV64),
}
ADAPTER = ("choose", "series", "unpack", "split_words", "divide", "modulo",
           "left_shift", "product", "sum", "difference", "negate", "right_shift")


def branch(arch, op):
    if arch == "x86_64":
        return op.startswith("j")
    if arch == "aarch64":
        return op in ("b", "cbnz", "cbz") or op.startswith("b.")
    return op == "j" or op.startswith("b")


def audit(arch, code):
    decoder = cs.Cs(*TARGETS[arch])
    decoder.detail = True
    instructions = list(decoder.disasm(code, 0x10000))
    if sum(i.size for i in instructions) != len(code):
        raise ValueError("incomplete disassembly")
    targets = set()
    for ins in instructions:
        if branch(arch, ins.mnemonic):
            dest = ins.operands[-1]
            if dest.type != cs.CS_OP_IMM:
                raise ValueError("expected direct branch")
            targets.add(dest.imm + (ins.address if arch == "riscv64" else 0))

    counts = Counter()
    regs, slots = {}, {}
    for ins in instructions:
        op, args = ins.mnemonic, ins.operands
        if ins.address in targets:
            regs.clear()
            slots.clear()
        if branch(arch, op) or op in ("call", "blr", "jalr", "ret", "brk", "ud2",
                                      "ebreak", "push", "pop", "xchg", "cqo", "idiv"):
            regs.clear()
            slots.clear()
            continue
        if op in ("cmp", "cmn", "test"):
            continue
        if op not in ("mov", "mv", "ldr", "str", "ld", "sd", "add", "sub", "addi",
                      "mul", "imul", "and", "or", "orr", "xor", "eor", "neg", "not",
                      "lea", "sll", "slli", "sra", "srai", "srli", "lsl", "asr", "shl",
                      "sar", "movabs", "movk", "movzx", "lui", "addiw", "xori", "seqz",
                      "sete", "cset", "csinv", "msub", "smulh", "mulh", "sdiv", "div", "rem"):
            raise ValueError(f"unclassified instruction {op}")
        # Restrict tracking to full-width GPRs. Forget aliases on narrow writes.
        store = op in ("str", "sd") or (op == "mov" and args[0].type == cs.CS_OP_MEM)
        reg = args[1] if store and op == "mov" else args[0]
        name = ins.reg_name(reg.reg) if reg.type == cs.CS_OP_REG else None
        if (not name or name in ("sp", "rsp", "zero", "xzr")
                or (arch == "x86_64" and reg.size != 8)
                or (arch == "aarch64" and name.startswith("w"))
                or (op == "imul" and len(args) == 1)):
            regs.clear()
            slots.clear()
            continue
        mem = next((a.mem for a in args if a.type == cs.CS_OP_MEM), None)
        stack = mem and ins.reg_name(mem.base) in ("sp", "rsp") and not getattr(mem, "index", 0)
        if store:
            if stack and mem.disp % 8 == 0:
                slots[mem.disp] = regs.setdefault(name, object())
            else:
                slots.clear()
            continue
        if stack and op in ("ldr", "ld", "mov") and mem.disp % 8 == 0:
            counts["loads"] += 1
            value = slots.setdefault(mem.disp, object())
            if regs.get(name) is value:
                counts["same"] += 1
            elif value in regs.values():
                counts["other"] += 1
            regs[name] = value
        elif op in ("mov", "mv") and args[1].type == cs.CS_OP_REG:
            src = ins.reg_name(args[1].reg)
            if src not in ("zero", "xzr"):
                counts["copies"] += 1
                value = regs.setdefault(src, object())
                if regs.get(name) is value:
                    counts["redundant"] += 1
                regs[name] = value
            else:
                regs.pop(name, None)
        else:
            regs.pop(name, None)
    return counts


def adapter_text(arch, name):
    # Armature ELF64 places .text in section 1.
    obj = Path(f"target/{arch}-{name}.o").read_bytes()
    table, = struct.unpack_from("<Q", obj, 40)
    offset, size = struct.unpack_from("<QQ", obj, table + 64 + 24)
    return obj[offset:offset + size]


def self_test():
    # Copy A to B and back, store A, then load into A and C.
    cases = {
        "x86_64": "4889c1 4889c8 48890424 488b0424 488b1424",
        "aarch64": "e10300aa e00301aa e00300f9 e00340f9 e20340f9",
        "riscv64": "93050500 13850500 2330a100 03350100 03360100",
    }
    expected = Counter(copies=2, redundant=1, loads=2, same=1, other=1)
    for arch, data in cases.items():
        actual = audit(arch, bytes.fromhex(data))
        if actual != expected:
            raise ValueError(f"{arch} copy audit self-test failed {actual}")


def main():
    self_test()
    print("target corpus copies redundant loads same other")
    with tempfile.TemporaryDirectory() as tmp:
        for arch in TARGETS:
            totals = [Counter(), Counter(), Counter()]
            for case in CASES:
                bodies = sample(arch, case, 1, Path(tmp) / "code")[-2:]
                for total, body in zip(totals, bodies):
                    total.update(audit(arch, body))
            for name in ADAPTER:
                totals[2].update(audit(arch, adapter_text(arch, name)))
            for label, total in zip(("input", "ordered", "adapter"), totals):
                print(arch, label, *(total[k] for k in ("copies", "redundant", "loads", "same", "other")))


if __name__ == "__main__":
    main()
