//! Scalar and overlap-safe copy intrinsics for mem::raw. No calls to the runtime or external symbols.
use compiler::native_mir::{MirFunc, MirInst, MirTy, ValueId};
use crate::typed::{CONST, STORE, ZEXT};

// interface/typed.h
const I32: i64 = 2;
const I64: i64 = 3;
const OR: i64 = 26;
const SHL: i64 = 36;
const LSHR: i64 = 38;
const TRUNC: i64 = 68;
const LOAD: i64 = 90;
const LOAD_U8: i64 = 93;
const LOAD_U16: i64 = 95;
const STORE8: i64 = 96;
const STORE16: i64 = 97;
const MOVE: i64 = 113;

#[derive(Clone, Copy)]
pub enum Access { Disabled, Native, Bytewise }

impl Access {
    pub fn new(allowed: bool, target: &str) -> Result<Self, String> {
        if !allowed { return Ok(Self::Disabled); }
        match target {
            "x86_64" | "x86_64-macos" | "x86_64-windows" | "aarch64" | "aarch64-macos" => Ok(Self::Native),
            "riscv64" | "riscv64+v" => Ok(Self::Bytewise),
            _ => Err(format!("unknown raw memory target {target:?}")),
        }
    }

    pub fn emit(
        self, f: &MirFunc, inst: &MirInst, id: impl Fn(&ValueId) -> Result<i64, String>,
        out: &mut Vec<i64>, next: &mut i64,
    ) -> Result<(), String> {
        if matches!(self, Self::Disabled) {
            return Err("raw memory requires --allow-memory".into());
        }
        let MirInst::HostInvoke { native_id, dest, dest_hi: None, layout: 0, args } = inst else {
            return Err("expected plain scalar raw memory invocation".into());
        };
        if f.ty(*dest) != MirTy::I64 || args.iter().any(|&v| f.ty(v) != MirTy::I64) {
            return Err("invalid raw memory signature".into());
        }
        if *native_id == common::MEM_COPY_ID {
            let [dst, src, count] = args.as_slice() else {
                return Err("expected copy destination, source and signed byte count".into());
            };
            // ARM_MOVE already produces Coil's zero unit word.
            out.extend([MOVE, id(dst)?, id(src)?, id(count)?]);
            *next += 1;
            return Ok(());
        }
        use common::{MEM_LOAD8_ID, MEM_LOAD16_ID, MEM_LOAD32_ID, MEM_LOAD64_ID,
                     MEM_STORE8_ID, MEM_STORE16_ID, MEM_STORE32_ID, MEM_STORE64_ID};
        let (store, size) = match *native_id {
            MEM_LOAD8_ID => (false, 1),
            MEM_LOAD16_ID => (false, 2),
            MEM_LOAD32_ID => (false, 4),
            MEM_LOAD64_ID => (false, 8),
            MEM_STORE8_ID => (true, 1),
            MEM_STORE16_ID => (true, 2),
            MEM_STORE32_ID => (true, 4),
            MEM_STORE64_ID => (true, 8),
            _ => return Err(format!("unsupported raw memory host {native_id}")),
        };
        if args.len() != 1 + usize::from(store) {
            return Err("invalid raw memory signature".into());
        }
        let ptr = id(&args[0])?;
        // Each opcode, even a store, consumes exactly one wire ID. The
        // final instruction produces the original HostInvoke result.
        let mut push = |words: &[i64]| {
            out.extend_from_slice(words);
            let result = *next;
            *next += 1;
            result
        };
        let width = if matches!(self, Self::Bytewise) { 1 } else { size };
        if store {
            let value = id(&args[1])?;
            match width {
                1 => {
                    push(&[STORE8, ptr, 0, value]);
                    for byte in 1..size {
                        let shift = push(&[CONST, I64, byte * 8]);
                        let bits = push(&[LSHR, value, shift]);
                        push(&[STORE8, ptr, byte, bits]);
                    }
                }
                2 => { push(&[STORE16, ptr, 0, value]); }
                4 => {
                    let bits = push(&[TRUNC, value]);
                    push(&[STORE, ptr, 0, bits]);
                }
                _ => { push(&[STORE, ptr, 0, value]); }
            }
            // Typed stores forward their input. Coil stores return unit.
            push(&[CONST, I64, 0]);
        } else {
            match width {
                1 => {
                    let mut bits = push(&[LOAD_U8, I64, ptr, 0]);
                    for byte in 1..size {
                        let part = push(&[LOAD_U8, I64, ptr, byte]);
                        let shift = push(&[CONST, I64, byte * 8]);
                        let high = push(&[SHL, part, shift]);
                        bits = push(&[OR, bits, high]);
                    }
                }
                2 => { push(&[LOAD_U16, I64, ptr, 0]); }
                4 => {
                    let bits = push(&[LOAD, I32, ptr, 0]);
                    push(&[ZEXT, bits]);
                }
                _ => { push(&[LOAD, I64, ptr, 0]); }
            }
        }
        Ok(())
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use common::{MEM_LOAD32_ID, MEM_STORE32_ID};

    fn test_body() -> MirFunc {
        let mut f = MirFunc::new("memory");
        f.types = vec![MirTy::I64; 3];
        f
    }

    fn emit(f: &MirFunc, op: &MirInst, access: Access) -> Result<(Vec<i64>, i64), String> {
        let mut words = Vec::new();
        let mut next = 2;
        access.emit(f, op, |id| Ok(id.0 as i64), &mut words, &mut next)?;
        Ok((words, next))
    }

    fn host(native_id: u16, args: Vec<ValueId>) -> MirInst {
        MirInst::HostInvoke { native_id, args, dest: ValueId(2), dest_hi: None, layout: 0 }
    }

    #[test]
    fn memory_requires_grant_and_exact_scalar_signature() {
        let f = test_body();
        let store = host(MEM_STORE32_ID, vec![ValueId(0), ValueId(1)]);
        assert!(emit(&f, &store, Access::Disabled).is_err());
        assert!(Access::new(true, "unknown").is_err());
        for malformed in [
            host(MEM_LOAD32_ID, vec![]),
            host(MEM_LOAD32_ID, vec![ValueId(0), ValueId(1)]),
            host(MEM_STORE32_ID, vec![ValueId(0)]),
            host(common::MEM_FETCH_ADD64_ID, vec![ValueId(0), ValueId(1)]),
            host(common::MEM_COPY_ID, vec![ValueId(0), ValueId(1)]),
            host(common::MEM_COPY_ID, vec![ValueId(0); 4]),
        ] {
            assert!(emit(&f, &malformed, Access::Native).is_err());
        }
        for index in 0..3 {
            let mut bad = test_body();
            bad.types[index] = MirTy::F64;
            assert!(emit(&bad, &store, Access::Bytewise).is_err());
        }
        let mut load = host(MEM_LOAD32_ID, vec![ValueId(0)]);
        if let MirInst::HostInvoke { layout, .. } = &mut load { *layout = 4; }
        assert!(emit(&f, &load, Access::Native).is_err());
        if let MirInst::HostInvoke { layout, dest_hi, .. } = &mut load {
            *layout = 0;
            *dest_hi = Some(ValueId(1));
        }
        assert!(emit(&f, &load, Access::Native).is_err());
    }

    #[test]
    fn store_yields_zero_and_rv64_uses_only_byte_accesses() {
        let f = test_body();
        let store = host(MEM_STORE32_ID, vec![ValueId(0), ValueId(1)]);
        let load = host(MEM_LOAD32_ID, vec![ValueId(0)]);
        assert_eq!(emit(&f, &store, Access::Native).unwrap(),
            (vec![TRUNC, 1, STORE, 0, 0, 2, CONST, I64, 0], 5));
        assert_eq!(emit(&f, &load, Access::Native).unwrap(),
            (vec![LOAD, I32, 0, 0, ZEXT, 2], 4));
        for arch in ["riscv64", "riscv64+v"] {
            let access = Access::new(true, arch).unwrap();
            let (words, next) = emit(&f, &store, access).unwrap();
            assert_eq!(next, 13);
            assert!(words.ends_with(&[STORE8, 0, 3, 10, CONST, I64, 0]));
            let (words, next) = emit(&f, &load, access).unwrap();
            assert_eq!(next, 15);
            assert!(words.ends_with(&[LOAD_U8, I64, 0, 3, CONST, I64, 24, SHL, 11, 12, OR, 10, 13]));
        }
    }
}
