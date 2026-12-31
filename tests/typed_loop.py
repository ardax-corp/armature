"""Measure stack traffic in the linked F32 prefix loop, including calls."""
from pathlib import Path
import struct
import sys

import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

from linked import TOP, STOP, function_symbols, load, prepare, registers

arch, binary, flags = sys.argv[1:]
unwind = bool(int(flags) & 2)
cpu, x, y, _, sp, pc, machine = registers(arch)
load(cpu, Path(binary), machine)
symbols = function_symbols(Path(binary))
cpu.mem_map(TOP - 8192, 16384)
data = TOP + 256
if arch == "x86_64":
    fp = x86.UC_X86_REG_XMM0
    kept = [getattr(x86, "UC_X86_REG_" + r)
            for r in ("RBX", "RBP", "R12", "R13", "R14", "R15")]
    volatile = [getattr(x86, "UC_X86_REG_" + r)
                for r in ("RAX", "RCX", "RDX", "RSI", "RDI", "R8", "R9", "R10", "R11")]
elif arch == "aarch64":
    fp = arm.UC_ARM64_REG_Q0
    kept = [getattr(arm, f"UC_ARM64_REG_X{i}") for i in range(19, 30)]
    volatile = [arm.UC_ARM64_REG_X0 + i for i in range(18)]
else:
    cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)
    fp = rv.UC_RISCV_REG_F10
    kept = [getattr(rv, f"UC_RISCV_REG_S{i}") for i in range(12)]
    volatile = [rv.UC_RISCV_REG_A0 + i for i in range(8)]
    volatile += [getattr(rv, f"UC_RISCV_REG_T{i}") for i in range(7)]


def clobber(uc, address, size, state):
    # The real C helper takes two float arguments and uses no integer inputs.
    assert (uc.reg_read(sp) + (8 if arch == "x86_64" else 0)) % 16 == 0
    for reg in volatile:
        uc.reg_write(reg, 0xdeadbeefdeadbeef)
    calls.append(address)


def stack_access(uc, access, address, size, value, state):
    traffic.append(address)


cpu.hook_add(u.UC_HOOK_CODE, clobber, begin=symbols["host_step"], end=symbols["host_step"])
cpu.hook_add(u.UC_HOOK_MEM_READ | u.UC_HOOK_MEM_WRITE, stack_access, begin=TOP - 8192, end=TOP - 1)
counts = {}
for n in (0, 1, 8, 64):
    calls, traffic = [], []
    for reg in kept:
        cpu.reg_write(reg, 0x1234000000000000 + reg)
    cpu.mem_write(data, struct.pack("<f", 0.25) * 64)
    cpu.reg_write(x, data)
    cpu.reg_write(y, n)
    cpu.reg_write(fp, 0xffffffff00000000 if arch == "riscv64" else 0)
    prepare(cpu, arch, sp)
    cpu.emu_start(symbols["typed_prefix"], STOP, count=8192)
    assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == TOP
    assert len(calls) == n and all(cpu.reg_read(r) == 0x1234000000000000 + r for r in kept)
    expected = [i * 0.25 for i in range(1, n + 1)] + [0.25] * (64 - n)
    assert cpu.mem_read(data, 256) == struct.pack("<64f", *expected)
    assert cpu.reg_read(fp) & 0xffffffff == int.from_bytes(struct.pack("<f", n * 0.25), "little")
    counts[n] = len(traffic)
    print(f"{arch} typed_prefix unwind={unwind} {n} calls, {len(traffic)} stack accesses, "
          f"{TOP - min(traffic, default=TOP)} bytes touched below caller SP")

# Only the link save/restore or x86 call/return should scale with n.
# Framed AArch64 and RV64 save the link register at function entry.
limit = 0 if unwind and arch != "x86_64" else 2
assert counts[64] - counts[1] <= limit * 63, (arch, counts)
