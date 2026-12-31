//! Direct linkage replaces a complete Coil loader transaction. Keep the
//! original FFI tags until validation, even for equal register widths.
use compiler::native_mir::{MirConst, MirFunc, MirInst as Inst, MirTy as Ty, Terminator, ValueId};
use std::collections::HashSet;

use common::tag::{
    BOOL, FLOAT as F64, FLOAT32 as F32, INT as I64, INT8 as I8, INT16 as I16, INT32 as I32,
    PTR, UINT8 as U8, UINT16 as U16, UINT32 as U32, UINT64 as U64, VOID,
};
use crate::typed::{CALL, CONST, DEMOTE, PROMOTE, TO_BOOL, ZEXT};

// Additional wire opcodes from adapters/typed.h.
const TRUNC: i64 = 68;
const SEXT: i64 = 69;
const SHL: i64 = 36;
const ASHR: i64 = 37;
const LSHR: i64 = 38;

struct Binding {
    name: String,
    symbol: String,
    tags: Vec<u32>,
}

#[derive(Default)]
pub struct Bindings(Vec<Binding>);

impl Bindings {
    pub fn add(&mut self, name: &str, symbol: &str, signature: &str) -> Result<(), String> {
        if name.is_empty() || symbol.is_empty() || symbol.contains([',', '\n', '\r', '\0']) {
            return Err("invalid extern name or symbol".into());
        }
        let mut tags = Vec::new();
        for token in signature.split(',') {
            tags.push(match token {
                "void" if tags.is_empty() => VOID,
                "i8" => I8, "i16" => I16, "i32" => I32, "i64" => I64,
                "u8" => U8, "u16" => U16, "u32" => U32, "u64" => U64,
                "bool" => BOOL, "f32" => F32, "f64" => F64, "ptr" => PTR,
                _ => return Err(format!("invalid extern type {token:?}")),
            });
        }
        if self.0.iter().any(|b| b.name == name || b.symbol == symbol) {
            return Err(format!("duplicate extern name or symbol for {name}"));
        }
        self.0.push(Binding { name: name.into(), symbol: symbol.into(), tags });
        Ok(())
    }

    pub fn is_empty(&self) -> bool { self.0.is_empty() }

    pub fn signatures(&self, words: &mut Vec<i64>, imports: &mut Vec<String>, memory: bool)
        -> Result<i64, String>
    {
        let start = words[5] + words[6];
        for binding in &self.0 {
            if !memory && binding.tags.contains(&PTR) {
                return Err("extern ptr requires --allow-memory".into());
            }
            if imports.contains(&binding.symbol) {
                return Err(format!("conflicting import {}", binding.symbol));
            }
            imports.push(binding.symbol.clone());
            words[6] += 1;
            for (i, &tag) in binding.tags.iter().enumerate() {
                words.push(match tag {
                    VOID => 6, F64 => 5, F32 => 4, I64 | U64 | PTR => 3,
                    BOOL if i != 0 => 1,
                    // Preserve the entire low byte of a returned C boolean.
                    _ => 2,
                });
                if i == 0 { words.push(binding.tags.len() as i64 - 1); }
            }
        }
        Ok(start)
    }

    pub fn emit(
        &self, f: &MirFunc, inst: &Inst, first: i64, id: impl Fn(&ValueId) -> Result<i64, String>,
        out: &mut Vec<i64>, next: &mut i64,
    ) -> Result<i64, String> {
        let Inst::ExternCall { dest, sig, args } = inst else { unreachable!() };
        let index = self.0.iter().position(|b| b.name == sig.symbol)
            .ok_or_else(|| format!("unbound extern {}", sig.symbol))?;
        let tags = &self.0[index].tags;
        if sig.variadic.is_some() || !sig.structs.is_empty() || sig.ret != tags[0]
            || sig.params != tags[1..] || args.len() != 3 + sig.params.len()
            || f.ty(*dest) != carrier(sig.ret)
        {
            return Err(format!("extern signature mismatch for {}", sig.symbol));
        }
        let mut inputs = Vec::with_capacity(sig.params.len());
        for (&tag, v) in sig.params.iter().zip(&args[3..]) {
            if f.ty(*v) != carrier(tag) { return Err("invalid extern argument carrier".into()); }
            let src = id(v)?;
            inputs.push(match tag {
                F32 => unary(out, next, DEMOTE, src),
                I8..=U32 => {
                    let word = unary(out, next, TRUNC, src);
                    narrow(out, next, tag, word)
                }
                _ => src,
            });
        }
        let site = out.len() as i64;
        out.extend([CALL, first + index as i64, inputs.len() as i64]);
        out.extend(inputs);
        // The enclosing encoder assigns the final instruction's ID.
        let result = *next;
        match sig.ret {
            F32 => { *next += 1; out.extend([PROMOTE, result]); }
            BOOL | I8..=U32 => {
                *next += 1;
                let low = narrow(out, next, sig.ret, result);
                let convert = match sig.ret { BOOL => TO_BOOL, I8..=I32 => SEXT, _ => ZEXT };
                out.extend([convert, low]);
            }
            _ => {}
        }
        Ok(site)
    }
}

fn carrier(tag: u32) -> Ty {
    match tag { F32 | F64 => Ty::F64, BOOL => Ty::Bool, _ => Ty::I64 }
}

fn unary(out: &mut Vec<i64>, next: &mut i64, op: i64, src: i64) -> i64 {
    out.extend([op, src]);
    *next += 1;
    *next - 1
}

// Sign or zero extend within an I32, before an argument or after a result.
fn narrow(out: &mut Vec<i64>, next: &mut i64, tag: u32, src: i64) -> i64 {
    let shift = match tag { I8 | U8 | BOOL => 24, I16 | U16 => 16, _ => return src };
    let n = *next;
    let right = if matches!(tag, I8 | I16) { ASHR } else { LSHR };
    out.extend([CONST, 2, shift, SHL, src, n, right, n + 1, n]);
    *next += 3;
    n + 2
}

// Ignore only validated loader values. They never receive local IDs, so
// any other use (including an outgoing edge) fails ordinary ID lookup.
pub fn loader_values(f: &MirFunc) -> Result<Vec<bool>, String> {
    if f.homes.is_empty() && f.cleanup.is_none() { return Ok(Vec::new()); }
    let mut skipped = vec![false; f.types.len()];
    let bad = "unsupported extern loader or cleanup";
    let pad = f.cleanup.as_ref().ok_or(bad)?;
    let [block] = pad.blocks.as_slice() else { return Err(bad.into()) };
    if pad.cleanup.is_some() || pad.entry != block.id || f.homes.iter().any(|t| *t != Ty::I64) {
        return Err(bad.into());
    }
    let mut homes = HashSet::new();
    for b in &f.blocks {
        for (i, inst) in b.insts.iter().enumerate() {
            let Inst::ExternCall { args, .. } = inst else { continue };
            let mut end = i;
            while end > 0 && matches!(b.insts[end - 1], Inst::Const { .. } | Inst::Cast { .. }
                | Inst::Bin { .. } | Inst::Cmp { .. } | Inst::Unary { .. }) {
                end -= 1;
            }
            let before = b.insts.get(end.checked_sub(9).ok_or(bad)?..end).ok_or(bad)?;
            let after = b.insts.get(i + 1..i + 10).ok_or(bad)?;
            for j in 0..3 {
                let [Inst::LoadStatic { dest, .. }, Inst::RcInc { src, guard: None, .. },
                    Inst::HomeStore { home, value, .. }] = &before[3*j..3*j+3] else { return Err(bad.into()) };
                let [Inst::Const { dest: zero, c: MirConst::I64(0) },
                    Inst::HomeStore { home: clear, value: v, .. },
                    Inst::RcDec { src: drop, guard: None, .. }] = &after[3*j..3*j+3] else { return Err(bad.into()) };
                if args.get(j) != Some(dest) || dest != src || dest != value || dest != drop
                    || home != clear || zero != v || !homes.insert(*home) {
                    return Err(bad.into());
                }
            }
            for inst in before.iter().chain(after) {
                skipped[inst.dest().index()] = true;
            }
        }
    }
    if homes.len() != f.homes.len() || homes.is_empty() { return Err(bad.into()); }
    let [drops @ .., Inst::HostInvoke { native_id: common::UNWIND_RESUME_ID, layout: 0, dest_hi: None, args, .. },
        Inst::Const { dest, c: MirConst::I64(0) }] = block.insts.as_slice() else { return Err(bad.into()) };
    if !args.is_empty() || drops.len() != homes.len() * 2
        || !matches!(&block.term, Some(Terminator::Return { lo: Some(v), hi: None, more }) if v == dest && more.is_empty()) {
        return Err(bad.into());
    }
    for pair in drops.chunks_exact(2) {
        let [Inst::HomeLoad { dest, home }, Inst::RcDec { src, guard: None, .. }] = pair else { return Err(bad.into()) };
        if *home as usize >= f.homes.len() || dest != src || !homes.remove(home) { return Err(bad.into()); }
    }
    Ok(skipped)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::MirExternSig;

    #[test]
    fn loader_requires_matched_homes_and_exact_cleanup() {
        let mut f = MirFunc::new("call");
        f.types = vec![Ty::I64; 19];
        f.homes = vec![Ty::I64; 3];
        let mut pad = MirFunc::new("cleanup");
        let body = &mut f.blocks[0].insts;
        let cleanup = &mut pad.blocks[0].insts;
        for i in 0..3 {
            let src = ValueId(3*i);
            body.extend([
                Inst::LoadStatic { dest: src, slot: i },
                Inst::RcInc { dest: ValueId(3*i+1), src, guard: None },
                Inst::HomeStore { dest: ValueId(3*i+2), home: i as u16, value: src },
            ]);
            cleanup.extend([
                Inst::HomeLoad { dest: ValueId(2*i), home: i as u16 },
                Inst::RcDec { dest: ValueId(2*i+1), src: ValueId(2*i), guard: None },
            ]);
        }
        body.push(Inst::ExternCall {
            dest: ValueId(9), args: vec![ValueId(0), ValueId(3), ValueId(6)],
            sig: Box::new(MirExternSig {
                symbol: "ping".into(), params: vec![], ret: VOID, variadic: None, structs: vec![],
            }),
        });
        for i in 0..3 {
            let zero = ValueId(10+3*i);
            body.extend([
                Inst::Const { dest: zero, c: MirConst::I64(0) },
                Inst::HomeStore { dest: ValueId(11+3*i), home: i as u16, value: zero },
                Inst::RcDec { dest: ValueId(12+3*i), src: ValueId(3*i), guard: None },
            ]);
        }
        cleanup.extend([
            Inst::HostInvoke { dest: ValueId(6), dest_hi: None, native_id: common::UNWIND_RESUME_ID,
                               layout: 0, args: vec![] },
            Inst::Const { dest: ValueId(7), c: MirConst::I64(0) },
        ]);
        pad.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(7)), hi: None, more: vec![] });
        f.cleanup = Some(Box::new(pad));
        let mask = loader_values(&f).unwrap();
        assert_eq!(mask.iter().filter(|&&b| b).count(), 18);
        assert!(!mask[9]);
        f.blocks[0].insts.swap(12, 15);
        assert!(loader_values(&f).is_err());
        f.blocks[0].insts.swap(12, 15);
        f.cleanup.as_mut().unwrap().blocks[0].insts.swap(1, 3);
        assert!(loader_values(&f).is_err());
    }
}
