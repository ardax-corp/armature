//! Read the Armature writer's relocatable ELF output for mixed AOT.
//! The producer selects self-contained functions. This checks object metadata,
//! not instruction semantics; it is not a validator for untrusted native code.

use crate::Leaf;
use object::read::elf::{ElfFile64, FileHeader, SectionHeader, Sym};
use object::{LittleEndian as Le, elf};
use std::collections::HashMap;

#[derive(Clone, Copy)]
pub(crate) struct Target {
    pub arch: &'static str,
    machine: u16,
    flags: u32,
    stride: u64,
}

// The RV64 profiles use the same LP64D calling convention. The writer
// never emits compressed instructions, including for the V profile.
const RV64: Target = Target {
    arch: "riscv64", machine: elf::EM_RISCV, flags: elf::EF_RISCV_FLOAT_ABI_DOUBLE, stride: 4,
};

pub(crate) const TARGETS: [Target; 4] = [
    Target { arch: "x86_64", machine: elf::EM_X86_64, flags: 0, stride: 1 },
    Target { arch: "aarch64", machine: elf::EM_AARCH64, flags: 0, stride: 4 },
    RV64,
    Target { arch: "riscv64+v", ..RV64 },
];

pub(crate) fn target(arch: &str) -> Result<Target, String> {
    TARGETS.into_iter().find(|t| t.arch == arch)
        .ok_or_else(|| format!("unsupported Linux leaf target {arch:?}"))
}

pub(crate) fn extract(
    object: &[u8],
    target: Target,
    names: &[String],
) -> Result<Vec<Result<Leaf, String>>, String> {
    let Target { arch, machine, flags, stride } = target;
    let file = ElfFile64::<Le>::parse(object).map_err(|e| format!("invalid leaf ELF: {e}"))?;
    let header = file.elf_header();
    if header.e_type(Le) != elf::ET_REL
        || header.e_machine(Le) != machine
        || header.e_flags(Le) != flags
        || header.e_ehsize(Le) != 64
        || header.e_phnum(Le) != 0
        || header.e_version(Le) != u32::from(elf::EV_CURRENT)
        || !matches!(
            header.e_ident().os_abi,
            elf::ELFOSABI_NONE | elf::ELFOSABI_LINUX
        )
    {
        return Err(format!("expected a Linux {arch} relocatable ELF object"));
    }

    let sections = file.elf_section_table();
    let mut text = None;
    let mut symtab = false;
    for (index, section) in sections.enumerate() {
        if section.sh_type(Le) == elf::SHT_SYMTAB {
            if symtab || section.sh_entsize(Le) != 24 || section.sh_size(Le) % 24 != 0 {
                return Err("invalid or duplicate ELF symbol table".into());
            }
            symtab = true;
        }
        let name = sections
            .section_name(Le, section)
            .map_err(|e| e.to_string())?;
        if name == b".text" && text.replace((index, section)).is_some() {
            return Err("duplicate ELF .text section".into());
        }
    }
    let (index, section) = text.ok_or("missing ELF .text section")?;
    let align = section.sh_addralign(Le);
    if !symtab
        || section.sh_type(Le) != elf::SHT_PROGBITS
        || section.sh_flags(Le) != u64::from(elf::SHF_ALLOC | elf::SHF_EXECINSTR)
        || section.sh_addr(Le) != 0
        || !align.is_power_of_two()
        || section.sh_offset(Le) < u64::from(header.e_ehsize(Le))
        || section.sh_size(Le) > header.e_shoff(Le).saturating_sub(section.sh_offset(Le))
        || section.sh_offset(Le) % align != 0
        || align < stride
        || section.sh_size(Le) % stride != 0
    {
        return Err("invalid ELF leaf section or alignment".into());
    }
    // Check headers, not a best-effort iterator over relocation entries.
    // A malformed relocation table must not look like an empty one.
    for s in sections.iter() {
        match s.sh_type(Le) {
            elf::SHT_REL | elf::SHT_RELA | elf::SHT_CREL => {
                let target = s.sh_info(Le) as usize;
                if target == 0 || target == index.0 || target >= sections.len() {
                    return Err("unsupported ELF text relocation".into());
                }
            }
            elf::SHT_RELR | elf::SHT_ANDROID_REL | elf::SHT_ANDROID_RELA | elf::SHT_ANDROID_RELR => {
                return Err("unsupported packed ELF relocations".into());
            }
            _ => {}
        }
    }

    let bytes = section.data(Le, object).map_err(|e| e.to_string())?;
    let table = file.elf_symbol_table();
    let mut functions = HashMap::with_capacity(names.len());
    // The Armature ELF writer lists function definitions in layout order.
    let mut end = 0;
    for symbol in table.iter() {
        if symbol.st_type() != elf::STT_FUNC || usize::from(symbol.st_shndx(Le)) != index.0 {
            continue;
        }
        let name = table.symbol_name(Le, symbol).map_err(|e| e.to_string())?;
        let start = symbol.st_value(Le);
        let size = symbol.st_size(Le);
        if start < end
            || start % align != 0
            || size == 0
            || size % stride != 0
        {
            return Err("invalid ELF leaf range or alignment".into());
        }
        end = start
            .checked_add(size)
            .filter(|&n| n <= bytes.len() as u64)
            .ok_or("ELF leaf outside .text")?;
        if symbol.st_bind() == elf::STB_GLOBAL
            && functions
                .insert(name, &bytes[start as usize..end as usize])
                .is_some()
        {
            return Err("duplicate ELF leaf function".into());
        }
    }

    Ok(names
        .iter()
        .map(|name| {
            functions
                .get(name.as_bytes())
                .map(|bytes| Leaf {
                    bytes: bytes.to_vec(),
                    align,
                })
                .ok_or_else(|| format!("missing ELF leaf function {name}"))
        })
        .collect())
}

#[cfg(test)]
mod tests {
    use super::*;

    // Minimal ELF64 with two four-byte bodies, padding and one shared
    // string table. Keep fixtures independent of the host assembler.
    const SYMBOL: usize = 88 + 24;
    const HEADERS: usize = 208;
    const TEXT: usize = HEADERS + 64;
    const REL: usize = HEADERS + 4 * 64;

    fn fixture(machine: u16) -> Vec<u8> {
        let mut b = vec![0; REL + 64];
        b[..7].copy_from_slice(b"\x7fELF\x02\x01\x01");
        b[16] = elf::ET_REL as u8;
        b[18..20].copy_from_slice(&machine.to_le_bytes());
        b[20] = 1;
        b[40] = HEADERS as u8;
        b[52] = 64;
        b[58] = 64;
        b[60] = 5;
        b[62] = 3;
        b[64..68].copy_from_slice(&[1, 2, 3, 4]);
        b[80..84].copy_from_slice(&[5, 6, 7, 8]);
        let strings = b"\0.text\0a\0b\0";
        b[160..160 + strings.len()].copy_from_slice(strings);
        for (at, name, start) in [(SYMBOL, 7, 0), (SYMBOL + 24, 9, 16)] {
            b[at] = name;
            b[at + 4] = 0x12;
            b[at + 6] = 1;
            b[at + 8] = start;
            b[at + 16] = 4;
        }
        b[TEXT] = 1;
        b[TEXT + 4] = elf::SHT_PROGBITS as u8;
        b[TEXT + 8] = 6;
        b[TEXT + 24] = 64;
        b[TEXT + 32] = 20;
        b[TEXT + 48] = 16;
        let sym = TEXT + 64;
        b[sym + 4] = elf::SHT_SYMTAB as u8;
        b[sym + 24] = 88;
        b[sym + 32] = 72;
        b[sym + 40] = 3;
        b[sym + 44] = 1;
        b[sym + 48] = 8;
        b[sym + 56] = 24;
        let strtab = sym + 64;
        b[strtab + 4] = elf::SHT_STRTAB as u8;
        b[strtab + 24] = 160;
        b[strtab + 32] = strings.len() as u8;
        b[strtab + 48] = 1;
        b[REL + 4] = elf::SHT_PROGBITS as u8;
        b
    }

    #[test]
    fn preserves_order_alignment_and_exact_symbol_sizes() {
        for target in TARGETS {
            let mut b = fixture(target.machine);
            b[48..52].copy_from_slice(&target.flags.to_le_bytes());
            let names = ["b", "absent", "a", "b"].map(String::from);
            let items = extract(&b, target, &names).unwrap();
            assert_eq!(items.len(), 4);
            assert_eq!(items[0].as_ref().unwrap().bytes, [5, 6, 7, 8]);
            assert!(items[1].is_err());
            assert_eq!(items[2].as_ref().unwrap().bytes, [1, 2, 3, 4]);
            assert_eq!(items[3].as_ref().unwrap().align, 16);
        }
    }

    #[test]
    fn rv64_requires_exact_lp64d_flags_and_whole_aligned_instructions() {
        let names = ["a".into()];
        let mut b = fixture(elf::EM_RISCV);
        b[48] = 4;
        b[TEXT + 48] = 4;
        for arch in ["riscv64", "riscv64+v"] {
            let t = target(arch).unwrap();
            assert_eq!(extract(&b, t, &names).unwrap()[0].as_ref().unwrap().align, 4);
            for (at, value) in [
                (48, 0), (48, 2), (48, 5), (48, 6), (48, 12), (51, 1),
                (TEXT + 48, 2), (TEXT + 24, 66), (TEXT + 32, 22),
                (SYMBOL + 8, 2), (SYMBOL + 16, 2),
            ] {
                let mut bad = b.clone();
                bad[at] = value;
                assert!(extract(&bad, t, &names).is_err(), "{arch}: byte {at} = {value}");
            }
        }
    }

    #[test]
    fn rejects_bad_headers_and_ranges_without_panicking() {
        let valid = fixture(elf::EM_AARCH64);
        let names = ["a".into()];
        let bad = |b: &[u8]| extract(b, target("aarch64").unwrap(), &names).is_err();
        assert!(extract(&valid, target("x86_64").unwrap(), &names).is_err());
        assert!(extract(&valid, target("riscv64").unwrap(), &names).is_err());
        for n in 0..valid.len() {
            assert!(bad(&valid[..n]));
        }
        for (at, value) in [
            (5, 2),
            (7, 9),
            (16, 2),
            (52, 0),
            (TEXT + 8, 2),
            (TEXT + 24, 0),
            (TEXT + 32, 150),
            (TEXT + 48, 3),
            (SYMBOL + 8, 1),
            (SYMBOL + 16, 0),
            (SYMBOL + 16, 3),
            (SYMBOL + 16, 20),
            (SYMBOL + 16, 24),
            (SYMBOL + 24, 7),
        ] {
            let mut b = valid.clone();
            b[at] = value;
            assert!(bad(&b), "mutated byte {at} to {value}");
        }
        let mut overflow = valid;
        overflow[SYMBOL + 32..SYMBOL + 40].copy_from_slice(&(u64::MAX - 15).to_le_bytes());
        overflow[SYMBOL + 40] = 16;
        assert!(bad(&overflow));
    }

    #[test]
    fn ignores_nonfunctions_and_rejects_even_malformed_text_relocations() {
        let names = ["a".into()];
        let mut b = fixture(elf::EM_X86_64);
        b[SYMBOL + 4] = 0x11;
        assert!(extract(&b, target("x86_64").unwrap(), &names).unwrap()[0].is_err());
        b[SYMBOL + 4] = 0x12;
        b[REL + 40] = 2;
        b[REL + 44] = 1;
        b[REL + 32] = 1;
        for kind in [elf::SHT_REL, elf::SHT_RELA] {
            b[REL + 4] = kind as u8;
            assert!(extract(&b, target("x86_64").unwrap(), &names).is_err());
        }
    }
}
