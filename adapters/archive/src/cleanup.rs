//! Recognize counted MIR lifetimes that can be expressed with explicit
//! ownership edges. Unrecognized cleanup must never be silently discarded.
use compiler::native_mir::{
    BlockId, MirCastKind as Cast, MirConst, MirFunc, MirGcKind, MirInst as Inst, MirTy as Ty, Terminator, ValueId,
};
use std::collections::HashSet;

// Both loader temporaries and managed joins use Coil's counted cleanup pad.
// Require exactly one unconditional drop per registered home before resume.
pub fn verify_cleanup(f: &MirFunc, mut homes: HashSet<u16>) -> Result<(), String> {
    let bad = "unsupported extern loader or cleanup";
    let pad = f.cleanup.as_ref().ok_or(bad)?;
    let [block] = pad.blocks.as_slice() else { return Err(bad.into()) };
    if pad.cleanup.is_some() || pad.entry != block.id || f.homes.iter().any(|t| *t != Ty::I64) {
        return Err(bad.into());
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
    Ok(())
}

// A terminal scalar read borrows a single owner saved for cleanup.
// Its source is either a branch merge or a share of a direct call result.
#[derive(Clone)]
pub struct OwnedRead {
    pub calls: std::ops::Range<usize>,
    pub block: BlockId,
    pub owner: ValueId,
    pub returned: Option<Returned>,
    pub result: ValueId,
    pub at: Option<ReadIndex>,
    pub release: ValueId,
}

#[derive(Clone, Copy)]
pub enum ReadIndex {
    Value(ValueId),
    Literal(i64),
}

#[derive(Clone, Copy)]
pub struct Returned {
    pub original: ValueId,
    pub retain: ValueId,
    pub release: ValueId,
}

impl OwnedRead {
    // After find has validated every transfer, require a caller-backed
    // source on every arm. No user call may intervene before the read.
    pub fn can_borrow(&self, f: &MirFunc) -> bool {
        if self.returned.is_some() || !self.calls.is_empty() { return false; }
        let Inst::Phi { args, .. } = &f.blocks[self.block.index()].insts[0]
            else { return false };
        args.iter().all(|&(pred, input)| {
            f.params.contains(&input) || matches!(f.blocks[pred.index()].insts.as_slice(),
                [.., Inst::Index { dest, array, .. }, Inst::RcInc { .. }]
                if *dest == input && f.params.contains(array))
        })
    }

    pub fn find(f: &MirFunc) -> Result<Option<Self>, String> {
        if f.homes.len() != 1 { return Ok(None); }
        let bad = "unsupported owned read or cleanup";
        let mut found = None;
        for b in &f.blocks {
            let [prefix @ .., op, Inst::Const { dest: zero, c: MirConst::I64(0) },
                Inst::HomeStore { home: 0, value: clear, .. },
                Inst::RcDec { dest: release, src: drop, guard: None }] = b.insts.as_slice()
            else { continue };

            // The frontend sometimes introduces a fresh index literal
            // after saving the owner instead of reusing an earlier value.
            let (prefix, literal) = match (prefix, op) {
                ([rest @ .., Inst::Const { dest, c: MirConst::I64(n) }],
                 Inst::Index { index, .. }) if dest == index => (rest, Some(*n)),
                _ => (prefix, None),
            };
            // Only an uninterrupted run of direct calls may precede
            // the read (or its private index literal). The producer call
            // remains separated from this run by the ownership transfer.
            let start = prefix.iter().rposition(|op| !matches!(op, Inst::Call { .. }))
                .map_or(0, |i| i + 1);
            let calls = start..prefix.len();
            let (prefix, between) = prefix.split_at(start);
            let mut private = HashSet::with_capacity(12);
            let (owner, view, returned) = match prefix {
                [Inst::Phi { dest, ty: Ty::HeapRef, args },
                 Inst::Cast { dest: bits, kind: Cast::Word, src, to: Ty::I64 },
                 Inst::HomeStore { home: 0, value, .. }] if dest == src && bits == value => {
                    if args.is_empty() { return Err(bad.into()); }
                    for &(pred, input) in args {
                        let from = f.blocks.get(pred.index()).ok_or(bad)?;
                        let Some(Inst::RcInc { dest, src, guard: None }) = from.insts.last()
                            else { return Err(bad.into()) };
                        if *src != input || f.ty(input) != Ty::HeapRef || !private.insert(*dest)
                            || !matches!(from.term, Some(Terminator::Jump { dest }) if dest == b.id)
                        {
                            return Err(bad.into());
                        }
                    }
                    (dest, dest, None)
                }
                [.., Inst::Call { dest: original, dest_hi: None, dest_more, .. },
                 Inst::Cow { dest, src, unique: false, field: None },
                 Inst::GcBarrier { dest: alias, kind: MirGcKind::Safepoint, object },
                 Inst::RcInc { dest: retain, src: target, guard: None },
                 Inst::Cast { dest: bits, kind: Cast::Word, src: saved, to: Ty::I64 },
                 Inst::HomeStore { home: 0, value, .. },
                 Inst::RcDec { dest: consumed, src: old, guard: None }] => {
                    if !dest_more.is_empty() || original != src || original != old
                        || f.ty(*original) != Ty::HeapRef || original == dest || original == alias || dest == alias
                        || dest != object || dest != target || dest != saved || bits != value
                    {
                        return Err(bad.into());
                    }
                    (dest, alias, Some(Returned {
                        original: *original, retain: *retain, release: *consumed,
                    }))
                }
                _ => continue,
            };
            // Neither the saved address bits nor MIR unit tokens have a
            // scalar representation in the emitted graph. The original
            // call result has also been consumed before this point.
            let erased = if returned.is_some() { 7 } else { 3 };
            private.extend(prefix[prefix.len() - erased..].iter().map(Inst::dest));
            private.extend(b.insts[b.insts.len() - 4..].iter().map(Inst::dest));
            if f.ty(*owner) != Ty::HeapRef || f.ty(*view) != Ty::HeapRef {
                return Err(bad.into());
            }
            let scalar = |v| matches!(f.ty(v), Ty::I64 | Ty::Bool | Ty::F64);
            for call in between {
                let Inst::Call { dest, dest_hi: None, dest_more, args, .. } = call
                    else { return Err(bad.into()) };
                if !dest_more.is_empty() || !scalar(*dest) || private.contains(dest)
                    || args.iter().any(|v| !scalar(*v) || private.contains(v))
                {
                    return Err(bad.into());
                }
            }
            let at = match op {
                Inst::ArrayLen { array, .. } if array == view => None,
                Inst::Index { array, index, .. } if array == view && f.ty(*index) == Ty::I64
                    && !private.contains(index) => {
                    Some(literal.map_or(ReadIndex::Value(*index), ReadIndex::Literal))
                }
                _ => return Err(bad.into()),
            };
            let result = op.dest();
            if !matches!(f.ty(result), Ty::I64 | Ty::F64 | Ty::Bool)
                || found.is_some() || owner != drop || clear != zero
                || !matches!(&b.term, Some(Terminator::Return {
                    lo: Some(v), hi: None, more }) if *v == result && more.is_empty())
            {
                return Err(bad.into());
            }
            found = Some(Self { block: b.id, owner: *owner, returned, result, at, release: *release, calls });
        }
        if found.is_some() {
            verify_cleanup(f, [0].into())?;
        }
        Ok(found)
    }
}

// The store takes the prepared owner. Its source may name a different
// object after copy-on-write or string compaction.
pub struct Replacement {
    pub retain: ValueId,
    pub keep: Option<ValueId>,
    pub store: ValueId,
    pub drops: Option<(ValueId, ValueId)>,
}

impl Replacement {
    pub fn find(f: &MirFunc, owning: bool) -> Result<Option<Self>, String> {
        if f.homes.is_empty() { return Ok(None); }
        let ([b], [outer, index, input]) = (f.blocks.as_slice(), f.params.as_slice())
            else { return Ok(None) };
        if !b.insts.iter().any(|op| matches!(op, Inst::StoreIndex { owned: Some(_), .. })) {
            return Ok(None);
        }
        let bad = "unsupported managed replacement or cleanup";
        if f.ty(*outer) != Ty::HeapRef || f.ty(*index) != Ty::I64 || f.ty(*input) != Ty::HeapRef
            || f.ret_ty != Some(Ty::I64)
        {
            return Err(bad.into());
        }
        let ops = if owning {
            let [Inst::Cast { dest, kind: Cast::Word, src, to: Ty::I64 },
                 Inst::HomeStore { home: 0, value, .. }, rest @ ..] = b.insts.as_slice()
                else { return Err(bad.into()) };
            if src != outer || dest != value { return Err(bad.into()); }
            rest
        } else {
            b.insts.as_slice()
        };
        let (retain, keep, saved, stored, rest) = match ops {
            [Inst::Cow { dest, src, unique: false, field: None },
             Inst::GcBarrier { dest: alias, kind: MirGcKind::Safepoint, object },
             Inst::RcInc { dest: rc, src: share, guard: None }, rest @ ..]
                if src == input && dest == object && dest == share =>
                (*rc, None, dest, alias, rest),
            [Inst::RcInc { dest: rc, src, guard: None },
             Inst::HostInvoke { dest, dest_hi: None, native_id: common::STRING_KEEP_ID,
                                layout: 0, args }, rest @ ..]
                if !owning && src == input && args.as_slice() == [*input] =>
                (*rc, Some(*dest), dest, dest, rest),
            _ => return Err(bad.into()),
        };
        let [Inst::Cast { dest: word, kind: Cast::Word, src, to: Ty::I64 },
             Inst::HomeStore { home, value, .. }, middle @ ..,
             Inst::Const { dest: zero, c: MirConst::I64(0) },
             Inst::HomeStore { home: clear, value: v, .. },
             Inst::Const { dest: unit, c: MirConst::I64(0) }] = rest else { return Err(bad.into()) };
        if src != saved || word != value || *home != u16::from(owning) || home != clear || zero != v
            || !matches!(&b.term, Some(Terminator::Return { lo: Some(x), hi: None, more })
                if x == unit && more.is_empty())
        {
            return Err(bad.into());
        }
        let (op, drops) = match middle {
            [op] if !owning => (op, None),
            [Inst::RcDec { dest: a, src, guard: None }, op,
             Inst::Const { dest: z, c: MirConst::I64(0) },
             Inst::HomeStore { home: 0, value: w, .. },
             Inst::RcDec { dest: b, src: xs, guard: None }]
                if owning && src == input && xs == outer && z == w => (op, Some((*a, *b))),
            _ => return Err(bad.into()),
        };
        let Inst::StoreIndex { dest, array, index: at, value: new, scalar: false,
                               owned: Some(owner), .. } = op else { return Err(bad.into()) };
        if array != outer || at != index || new != stored || owner != stored {
            return Err(bad.into());
        }
        verify_cleanup(f, (0..=*home).collect())?;
        // The consuming failure path drops the destination before the
        // prepared child. A set of home numbers alone cannot prove order.
        if owning && !matches!(f.cleanup.as_ref().and_then(|p| p.blocks[0].insts.first()),
                              Some(Inst::HomeLoad { home: 0, .. })) {
            return Err(bad.into());
        }
        Ok(Some(Self { retain, keep, store: *dest, drops }))
    }
}

#[cfg(test)]
pub(crate) fn single_drop() -> Box<MirFunc> {
    let mut pad = MirFunc::new("cleanup");
    pad.blocks[0].insts = vec![
        Inst::HomeLoad { dest: ValueId(0), home: 0 },
        Inst::RcDec { dest: ValueId(1), src: ValueId(0), guard: None },
        Inst::HostInvoke { dest: ValueId(2), dest_hi: None, native_id: common::UNWIND_RESUME_ID,
                           layout: 0, args: vec![] },
        Inst::Const { dest: ValueId(3), c: MirConst::I64(0) },
    ];
    pad.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
    Box::new(pad)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn returned_row() -> MirFunc {
        let mut f = MirFunc::new("returned");
        f.types = vec![Ty::HeapRef, Ty::HeapRef, Ty::HeapRef, Ty::Bool, Ty::I64,
                       Ty::Bool, Ty::Bool, Ty::I64, Ty::I64, Ty::I64, Ty::Bool, Ty::Bool];
        f.ret_ty = Some(Ty::I64);
        f.homes.push(Ty::I64);
        f.cleanup = Some(single_drop());
        f.blocks[0].insts = vec![
            Inst::Call { dest: ValueId(0), target: compiler::native_mir::Label(9),
                         dest_hi: None, dest_more: vec![], args: vec![] },
            Inst::Cow { dest: ValueId(1), src: ValueId(0), unique: false, field: None },
            Inst::GcBarrier { dest: ValueId(2), kind: MirGcKind::Safepoint, object: ValueId(1) },
            Inst::RcInc { dest: ValueId(3), src: ValueId(1), guard: None },
            Inst::Cast { dest: ValueId(4), kind: Cast::Word, src: ValueId(1), to: Ty::I64 },
            Inst::HomeStore { dest: ValueId(5), home: 0, value: ValueId(4) },
            Inst::RcDec { dest: ValueId(6), src: ValueId(0), guard: None },
            Inst::Const { dest: ValueId(7), c: MirConst::I64(-1) },
            Inst::Index { dest: ValueId(8), array: ValueId(2), index: ValueId(7), unchecked: true },
            Inst::Const { dest: ValueId(9), c: MirConst::I64(0) },
            Inst::HomeStore { dest: ValueId(10), home: 0, value: ValueId(9) },
            Inst::RcDec { dest: ValueId(11), src: ValueId(1), guard: None },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(8)), hi: None, more: vec![] });
        f
    }

    #[test]
    fn returned_row_requires_distinct_original_and_share_lifetimes() {
        let mut f = returned_row();
        let plan = OwnedRead::find(&f).unwrap().unwrap();
        assert_eq!(plan.calls, 7..7);
        assert!(matches!(plan.at, Some(ReadIndex::Literal(-1))));
        assert_eq!(plan.returned.unwrap().original, ValueId(0));
        for (i, replacement) in [
            (2, Inst::GcBarrier { dest: ValueId(2), kind: MirGcKind::Safepoint, object: ValueId(0) }),
            (3, Inst::RcInc { dest: ValueId(3), src: ValueId(0), guard: None }),
            (4, Inst::Cast { dest: ValueId(4), kind: Cast::Word, src: ValueId(0), to: Ty::I64 }),
            (6, Inst::RcDec { dest: ValueId(6), src: ValueId(1), guard: None }),
            (8, Inst::Index { dest: ValueId(8), array: ValueId(0), index: ValueId(7), unchecked: false }),
            (11, Inst::RcDec { dest: ValueId(11), src: ValueId(0), guard: None }),
        ] {
            let old = std::mem::replace(&mut f.blocks[0].insts[i], replacement);
            assert!(OwnedRead::find(&f).is_err());
            f.blocks[0].insts[i] = old;
        }
    }

    fn scalar_call(dest: u32, arg: u32) -> Inst {
        Inst::Call { dest: ValueId(dest), target: compiler::native_mir::Label(10),
            dest_hi: None, dest_more: vec![], args: vec![ValueId(arg)] }
    }

    #[test]
    fn live_row_accepts_chained_scalar_calls_and_preserves_index_literal() {
        let mut f = returned_row();
        f.types.extend([Ty::I64, Ty::I64, Ty::I64]);
        f.params.push(ValueId(12));
        f.blocks[0].insts.splice(7..7, [scalar_call(13, 12), scalar_call(14, 13)]);
        let plan = OwnedRead::find(&f).unwrap().unwrap();
        assert_eq!(plan.calls, 7..9);
        assert!(matches!(plan.at, Some(ReadIndex::Literal(-1))));
        f.blocks[0].insts.remove(9);
        if let Inst::Index { index, .. } = &mut f.blocks[0].insts[9] { *index = ValueId(14); }
        let plan = OwnedRead::find(&f).unwrap().unwrap();
        assert_eq!(plan.calls, 7..9);
        assert!(matches!(plan.at, Some(ReadIndex::Value(ValueId(14)))));
        if let Inst::Index { index, .. } = &mut f.blocks[0].insts[9] { *index = ValueId(4); }
        assert!(OwnedRead::find(&f).is_err());
    }

    #[test]
    fn live_calls_cannot_observe_cleanup_tokens_or_take_managed_values() {
        let mut f = returned_row();
        f.types.extend([Ty::I64, Ty::I64, Ty::I64]);
        f.params.push(ValueId(12));
        f.blocks[0].insts[7] = scalar_call(7, 12);
        assert_eq!(OwnedRead::find(&f).unwrap().unwrap().calls, 7..8);
        for arg in [0, 1, 2, 3, 4, 5, 6, 9, 10, 11] {
            f.blocks[0].insts[7] = scalar_call(7, arg);
            assert!(OwnedRead::find(&f).is_err());
        }
        f.blocks[0].insts[7] = scalar_call(7, 12);
        f.types[7] = Ty::HeapRef;
        assert!(OwnedRead::find(&f).is_err());
        f.types[7] = Ty::I64;
        if let Inst::Call { dest_hi, .. } = &mut f.blocks[0].insts[7] {
            *dest_hi = Some(ValueId(13));
        }
        assert!(OwnedRead::find(&f).is_err());
        f.blocks[0].insts[7] = Inst::Cast {
            dest: ValueId(7), kind: Cast::Word, src: ValueId(1), to: Ty::I64,
        };
        assert!(!matches!(OwnedRead::find(&f), Ok(Some(_))));
    }

    #[test]
    fn replacement_checks_the_actual_owner_not_just_the_slot() {
        let mut f = MirFunc::new("write");
        f.types = vec![Ty::HeapRef, Ty::I64, Ty::HeapRef, Ty::HeapRef, Ty::HeapRef,
                       Ty::Bool, Ty::I64, Ty::Bool, Ty::HeapRef, Ty::I64, Ty::Bool, Ty::I64];
        f.params = vec![ValueId(0), ValueId(1), ValueId(2)];
        f.ret_ty = Some(Ty::I64);
        f.homes.push(Ty::I64);
        f.cleanup = Some(single_drop());
        f.blocks[0].insts = vec![
            Inst::Cow { dest: ValueId(3), src: ValueId(2), unique: false, field: None },
            Inst::GcBarrier { dest: ValueId(4), kind: MirGcKind::Safepoint, object: ValueId(3) },
            Inst::RcInc { dest: ValueId(5), src: ValueId(3), guard: None },
            Inst::Cast { dest: ValueId(6), kind: Cast::Word, src: ValueId(3), to: Ty::I64 },
            Inst::HomeStore { dest: ValueId(7), home: 0, value: ValueId(6) },
            Inst::StoreIndex { dest: ValueId(8), array: ValueId(0), index: ValueId(1),
                value: ValueId(4), unchecked: true, scalar: false, owned: Some(ValueId(4)) },
            Inst::Const { dest: ValueId(9), c: MirConst::I64(0) },
            Inst::HomeStore { dest: ValueId(10), home: 0, value: ValueId(9) },
            Inst::Const { dest: ValueId(11), c: MirConst::I64(0) },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(11)), hi: None, more: vec![] });
        let plan = Replacement::find(&f, false).unwrap().unwrap();
        assert_eq!(plan.store, ValueId(8));
        assert!(Replacement::find(&f, true).is_err());
        for (i, replacement) in [
            (0, Inst::Cow { dest: ValueId(3), src: ValueId(2), unique: true, field: None }),
            (1, Inst::GcBarrier { dest: ValueId(4), kind: MirGcKind::Safepoint, object: ValueId(2) }),
            (2, Inst::RcInc { dest: ValueId(5), src: ValueId(2), guard: None }),
            (5, Inst::StoreIndex { dest: ValueId(8), array: ValueId(0), index: ValueId(1),
                value: ValueId(4), unchecked: false, scalar: false, owned: Some(ValueId(2)) }),
            (7, Inst::HomeStore { dest: ValueId(10), home: 0, value: ValueId(6) }),
        ] {
            let original = std::mem::replace(&mut f.blocks[0].insts[i], replacement);
            assert!(Replacement::find(&f, false).is_err());
            f.blocks[0].insts[i] = original;
        }
        f.cleanup = None;
        assert!(Replacement::find(&f, false).is_err());
    }

    #[test]
    fn owner_join_requires_matching_retain_clear_drop_and_pad() {
        let mut f = MirFunc::new("selected");
        f.types = vec![Ty::HeapRef, Ty::Bool, Ty::HeapRef, Ty::I64, Ty::Bool,
                       Ty::I64, Ty::I64, Ty::Bool, Ty::Bool];
        f.params.push(ValueId(0));
        f.ret_ty = Some(Ty::I64);
        f.homes.push(Ty::I64);
        let mut tail = f.blocks[0].clone();
        tail.id = BlockId(1);
        f.blocks[0].insts.push(Inst::RcInc { dest: ValueId(1), src: ValueId(0), guard: None });
        f.blocks[0].term = Some(Terminator::Jump { dest: tail.id });
        tail.insts = vec![
            Inst::Phi { dest: ValueId(2), ty: Ty::HeapRef, args: vec![(BlockId(0), ValueId(0))] },
            Inst::Cast { dest: ValueId(3), kind: Cast::Word, src: ValueId(2), to: Ty::I64 },
            Inst::HomeStore { dest: ValueId(4), home: 0, value: ValueId(3) },
            Inst::ArrayLen { dest: ValueId(5), array: ValueId(2) },
            Inst::Const { dest: ValueId(6), c: MirConst::I64(0) },
            Inst::HomeStore { dest: ValueId(7), home: 0, value: ValueId(6) },
            Inst::RcDec { dest: ValueId(8), src: ValueId(2), guard: None },
        ];
        tail.term = Some(Terminator::Return { lo: Some(ValueId(5)), hi: None, more: vec![] });
        f.blocks.push(tail);
        f.cleanup = Some(single_drop());
        assert!(OwnedRead::find(&f).unwrap().unwrap().can_borrow(&f));
        for (i, replacement) in [
            (3, Inst::ArrayLen { dest: ValueId(5), array: ValueId(0) }),
            (5, Inst::HomeStore { dest: ValueId(7), home: 0, value: ValueId(3) }),
            (6, Inst::RcDec { dest: ValueId(8), src: ValueId(0), guard: None }),
        ] {
            let original = std::mem::replace(&mut f.blocks[1].insts[i], replacement);
            assert!(OwnedRead::find(&f).is_err());
            f.blocks[1].insts[i] = original;
        }
        f.types.extend([Ty::I64, Ty::I64]);
        f.params.push(ValueId(9));
        f.blocks[1].insts.insert(3, scalar_call(10, 9));
        let plan = OwnedRead::find(&f).unwrap().unwrap();
        assert_eq!(plan.calls, 3..4);
        assert!(!plan.can_borrow(&f));
        for arg in [0, 1, 2, 3, 4] {
            f.blocks[1].insts[3] = scalar_call(10, arg);
            assert!(OwnedRead::find(&f).is_err());
        }
        f.blocks[1].insts.remove(3);
        let keep = f.blocks[0].insts.pop().unwrap();
        assert!(OwnedRead::find(&f).is_err());
        f.blocks[0].insts.push(keep);
        f.cleanup.as_mut().unwrap().blocks[0].insts.remove(1);
        assert!(OwnedRead::find(&f).is_err());
    }
}
