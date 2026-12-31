"""Compare reported package bounds with SP and memory on every executed instruction."""
import sys
from pathlib import Path

import unicorn as u
from unicorn import arm64_const as arm, riscv_const as rv, x86_const as x86

BASE, STOP, SP, OUTPUT = 0x100000, 0x180000, 0x300000, 0x400000


def check(arch, path, name, args):
    records = {}
    for line in path.with_suffix(".bin.stack").read_text().splitlines():
        label, offset, depth = line.split()
        records[label] = int(offset), int(depth)
    entry, bound = records[name]
    if arch == "x86_64":
        cpu = u.Uc(u.UC_ARCH_X86, u.UC_MODE_64)
        sp, pc = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP
        registers = [x86.UC_X86_REG_RDI, x86.UC_X86_REG_RSI, x86.UC_X86_REG_RDX,
                     x86.UC_X86_REG_RCX, x86.UC_X86_REG_R8, x86.UC_X86_REG_R9]
    elif arch == "aarch64":
        cpu = u.Uc(u.UC_ARCH_ARM64, u.UC_MODE_ARM)
        sp, pc = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC
        registers = range(arm.UC_ARM64_REG_X0, arm.UC_ARM64_REG_X0 + 8)
        cpu.reg_write(arm.UC_ARM64_REG_LR, STOP)
    else:
        assert arch == "riscv64"
        cpu = u.Uc(u.UC_ARCH_RISCV, u.UC_MODE_RISCV64)
        sp, pc = rv.UC_RISCV_REG_SP, rv.UC_RISCV_REG_PC
        registers = range(rv.UC_RISCV_REG_A0, rv.UC_RISCV_REG_A0 + 8)
        cpu.reg_write(rv.UC_RISCV_REG_RA, STOP)
        cpu.reg_write(rv.UC_RISCV_REG_MSTATUS, 3 << 13)

    code = path.read_bytes()
    cpu.mem_map(BASE, (len(code) + 4095) & -4096)
    cpu.mem_write(BASE, code)
    cpu.mem_map(OUTPUT, 4096)
    cpu.mem_map(STOP, 4096)  # Fetchable return PC for the emulator stop hook.
    cpu.mem_map(SP - 65536, 65536)
    cpu.reg_write(sp, SP)
    if arch == "x86_64":
        cpu.mem_write(SP - 8, STOP.to_bytes(8, "little"))
        cpu.reg_write(sp, SP - 8)
    # All floating inputs start at +0.0 and occupy independent registers.
    assert len(args) <= len(registers)
    for reg, value in zip(registers, args):
        cpu.reg_write(reg, value)

    low = SP
    reached = set()

    def instruction(machine, address, size, data):
        nonlocal low
        low = min(low, machine.reg_read(sp))
        reached.add(address - BASE)

    def memory(machine, access, address, size, value, data):
        nonlocal low
        low = min(low, address)

    cpu.hook_add(u.UC_HOOK_CODE, instruction)
    cpu.hook_add(u.UC_HOOK_MEM_READ | u.UC_HOOK_MEM_WRITE, memory, begin=SP - 65536, end=SP - 1)
    cpu.emu_start(BASE + entry, STOP, count=100000)
    assert cpu.reg_read(pc) == STOP and cpu.reg_read(sp) == SP
    assert sum(offset in reached for offset, _ in records.values()) >= 2
    assert 0 < SP - low <= bound, (arch, name, SP - low, bound)


def main(arch, directory):
    check(arch, directory / "group.bin", "group_run", [3, 4, 1])
    check(arch, directory / "result-group.bin", "result_run", [3, 4, 1, OUTPUT])
    for x in (9, (1 << 63) - 1):
        check(arch, directory / "checked-group.bin", "checked_run", [x, 2, 6, 3, 0, OUTPUT])
    check(arch, directory / "checked-loop.bin", "checked_loop", [16, 5, 1, 0, OUTPUT])


if __name__ == "__main__":
    main(sys.argv[1], Path(sys.argv[2]))
