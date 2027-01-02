"""Load a freestanding ELF shared library at two addresses without an SDK."""
import struct
import sys

from elftools.elf.elffile import ELFFile
from elftools.elf.relocation import RelocationSection
from unicorn import Uc, UC_ARCH_ARM64, UC_ARCH_X86, UC_MODE_ARM, UC_MODE_64
from unicorn import arm64_const as arm, x86_const as x86


def run(elf, aarch64, base):
    assert elf.elfclass == 64 and elf.little_endian and elf["e_type"] == "ET_DYN"
    assert elf["e_machine"] == ("EM_AARCH64" if aarch64 else "EM_X86_64")
    assert elf.get_section_by_name(".eh_frame") and elf.get_section_by_name(".debug_line")
    cpu = Uc(UC_ARCH_ARM64, UC_MODE_ARM) if aarch64 else Uc(UC_ARCH_X86, UC_MODE_64)
    page = 16384
    for seg in elf.iter_segments(type="PT_LOAD"):
        addr = base + seg["p_vaddr"]
        assert seg["p_align"] >= page and (addr - seg["p_offset"]) % page == 0
        start = addr & -page
        end = (addr + seg["p_memsz"] + page - 1) & -page
        flags = seg["p_flags"]
        perms = (flags & 4) >> 2 | (flags & 2) | (flags & 1) << 2
        cpu.mem_map(start, end - start, perms)
        cpu.mem_write(addr, seg.data())

    # Resolve the fixture's absolute pointers, GOT entries and PLT calls.
    absolute, glob, jump = (257, 1025, 1026) if aarch64 else (1, 6, 7)
    seen = set()
    for section in elf.iter_sections():
        if not isinstance(section, RelocationSection) or not section["sh_flags"] & 2:
            continue
        symbols = elf.get_section(section["sh_link"])
        for reloc in section.iter_relocations():
            kind = reloc["r_info_type"]
            assert kind in (absolute, glob, jump)
            seen.add(kind)
            sym = symbols.get_symbol(reloc["r_info_sym"])
            assert sym["st_shndx"] != "SHN_UNDEF"
            value = base + sym["st_value"] + reloc["r_addend"]
            cpu.mem_write(base + reloc["r_offset"], struct.pack("<Q", value))
    assert seen == {absolute, glob, jump}

    stop = 0x70000000
    cpu.mem_map(stop - 65536, 65536 + page)
    if aarch64:
        sp, pc, result = arm.UC_ARM64_REG_SP, arm.UC_ARM64_REG_PC, arm.UC_ARM64_REG_X0
        cpu.reg_write(sp, stop)
        cpu.reg_write(arm.UC_ARM64_REG_LR, stop)
        cpu.reg_write(arm.UC_ARM64_REG_X18, 0x13579BDF)
    else:
        sp, pc, result = x86.UC_X86_REG_RSP, x86.UC_X86_REG_RIP, x86.UC_X86_REG_RAX
        cpu.reg_write(sp, stop - 8)
        cpu.mem_write(stop - 8, struct.pack("<Q", stop))
    entry, = elf.get_section_by_name(".dynsym").get_symbol_by_name("run_data")
    cpu.emu_start(base + entry["st_value"], stop, count=4096)
    assert cpu.reg_read(pc) == stop and cpu.reg_read(sp) == stop
    assert cpu.reg_read(result) == 0, f"tests/data.c failed at line {cpu.reg_read(result)}"
    if aarch64:
        assert cpu.reg_read(arm.UC_ARM64_REG_X18) == 0x13579BDF


with open(sys.argv[1], "rb") as stream:
    library = ELFFile(stream)
    if sys.argv[2].endswith("-freebsd"):
        assert library["e_ident"]["EI_OSABI"] == "ELFOSABI_FREEBSD"
    for address in (0x100000, 0x120000000):
        run(library, sys.argv[2].startswith("aarch64-"), address)
    print(sys.argv[2], "shared library passed at both load addresses")
