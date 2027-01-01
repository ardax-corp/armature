//! Prove that replacing an array with immutable data cannot expose its
//! address, suppress a mutation, or disturb a different cleanup lifetime.
use crate::cleanup::verify_cleanup;
use compiler::native_mir::{MirCastKind, MirConst, MirFunc, MirInst as Inst, MirTy as Ty};
use std::collections::HashSet;

/// Input has passed MIR verification. Preserve the scalar Index and its
/// original value ID for bounds checks, diagnostics and source mapping.
pub fn analyze(f: &MirFunc) -> Result<Vec<bool>, String> {
    let bad = "expected a private scalar read of a frozen table";
    let mut skip = vec![false; f.types.len()];
    // Blocks need not be in dominance order. Record every use outside
    // recognized lifetimes, including phi operands and terminators.
    let mut external = vec![false; f.types.len()];
    let mut homes = HashSet::new();
    for block in &f.blocks {
        let mut rest = block.insts.as_slice();
        while let Some((inst, tail)) = rest.split_first() {
            if !matches!(inst, Inst::LoadStatic { dest, .. } if f.ty(*dest) == Ty::HeapRef) {
                if matches!(inst, Inst::HomeLoad { .. } | Inst::HomeStore { .. }) {
                    return Err(bad.into());
                }
                for v in inst.operands() { external[v.index()] = true; }
                rest = tail;
                continue;
            }
            let owner = inst.dest();
            let [Inst::RcInc { src, guard: None, .. },
                 Inst::Cast { dest: bits, src: saved, kind: MirCastKind::Word, to: Ty::I64 },
                 Inst::HomeStore { value, home, .. }, after @ ..] = tail
                else { return Err(bad.into()) };
            if *src != owner || *saved != owner || value != bits || !homes.insert(*home) {
                return Err(bad.into());
            }
            // The compiler can place an index literal after rooting the
            // array. Keep the literal in the ordinary scalar stream.
            let after = match after {
                [Inst::Const { dest, c: MirConst::I64(_) }, Inst::Index { index, .. }, ..]
                    if dest == index => &after[1..],
                _ => after,
            };
            let [Inst::Index { dest, array, index, .. },
                 Inst::Const { dest: zero, c: MirConst::I64(0) },
                 Inst::HomeStore { home: clear, value: reset, .. },
                 Inst::RcDec { src: drop, guard: None, .. }, next @ ..] = after
                else { return Err(bad.into()) };
            if *array != owner || *drop != owner || clear != home || reset != zero
                || f.ty(*index) != Ty::I64 || !matches!(f.ty(*dest), Ty::I64 | Ty::F64)
            {
                return Err(bad.into());
            }
            external[index.index()] = true;
            for erased in rest[..4].iter().chain(&after[1..4]) {
                skip[erased.dest().index()] = true;
            }
            rest = next;
        }
        for v in block.term.as_ref().ok_or(bad)?.uses() {
            external[v.index()] = true;
        }
    }
    if skip.iter().zip(external).any(|(&erased, used)| erased && used) {
        return Err("frozen table or cleanup value escapes its read".into());
    }
    verify_cleanup(f, homes)?;
    Ok(skip)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Terminator, ValueId as V};

    fn read() -> MirFunc {
        let mut f = MirFunc::new("table");
        f.types = vec![Ty::I64, Ty::HeapRef, Ty::Bool, Ty::I64, Ty::Bool,
                       Ty::I64, Ty::I64, Ty::Bool, Ty::Bool];
        f.ret_ty = Some(Ty::I64);
        f.homes.push(Ty::I64);
        f.cleanup = Some(crate::cleanup::single_drop());
        f.blocks[0].insts = vec![
            Inst::LoadStatic { dest: V(0), slot: 0 },
            Inst::LoadStatic { dest: V(1), slot: 1 },
            Inst::RcInc { dest: V(2), src: V(1), guard: None },
            Inst::Cast { dest: V(3), src: V(1), kind: MirCastKind::Word, to: Ty::I64 },
            Inst::HomeStore { dest: V(4), home: 0, value: V(3) },
            Inst::Index { dest: V(5), array: V(1), index: V(0), unchecked: false },
            Inst::Const { dest: V(6), c: MirConst::I64(0) },
            Inst::HomeStore { dest: V(7), home: 0, value: V(6) },
            Inst::RcDec { dest: V(8), src: V(1), guard: None },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(V(5)), hi: None, more: vec![] });
        f
    }

    #[test]
    fn preserve_scalar_index_and_result() {
        let mut f = read();
        let expected = vec![false, true, true, true, true, false, true, true, true];
        assert_eq!(analyze(&f).unwrap(), expected);
        f.blocks[0].insts.remove(0);
        f.blocks[0].insts.insert(4, Inst::Const { dest: V(0), c: MirConst::I64(3) });
        f.types[5] = Ty::F64;
        f.ret_ty = Some(Ty::F64);
        assert_eq!(analyze(&f).unwrap(), expected);
    }

    #[test]
    fn reject_escape_or_second_access() {
        let mut f = read();
        f.blocks[0].term = Some(Terminator::Return { lo: Some(V(3)), hi: None, more: vec![] });
        assert!(analyze(&f).is_err());
        for inst in [
            Inst::Index { dest: V(9), array: V(1), index: V(0), unchecked: true },
            Inst::HomeLoad { dest: V(9), home: 0 },
            Inst::StoreIndex { dest: V(9), array: V(1), index: V(0), value: V(5),
                               scalar: true, owned: None, unchecked: false },
        ] {
            let mut f = read();
            f.types.push(Ty::I64);
            f.blocks[0].insts.push(inst);
            assert!(analyze(&f).is_err());
        }
    }

    #[test]
    fn reject_private_index_or_wrong_cleanup() {
        let mut f = read();
        if let Inst::Index { index, .. } = &mut f.blocks[0].insts[5] { *index = V(3); }
        assert!(analyze(&f).is_err());
        let mut f = read();
        if let Inst::HomeStore { value, .. } = &mut f.blocks[0].insts[7] { *value = V(0); }
        assert!(analyze(&f).is_err());
        let mut f = read();
        f.cleanup = None;
        assert!(analyze(&f).is_err());
    }
}
