//! Counted cleanup for borrowed or factory-owned seeds shifted through loop phis.
//! The caller has proved the four-block loop and the phi transfer graph.
use compiler::native_mir::{
    BlockId, MirCastKind as Cast, MirConst, MirFunc, MirInst as Inst, MirTy as Ty, ValueId,
};
use std::collections::HashSet;

const BAD: &str = "unsupported carried capture cleanup";

// Only consume exact, adjacent sequences. Ordinary instructions are checked
// separately for stray ownership effects and uses of erased results.
#[derive(Default)]
struct Cleanup {
    skipped: HashSet<ValueId>,
    clears: HashSet<ValueId>,
}

impl Cleanup {
    fn retain(&mut self, op: &Inst, root: ValueId) -> Result<(), String> {
        let Inst::RcInc { dest, src, guard: None } = op else { return Err(BAD.into()) };
        if *src != root { return Err(BAD.into()); }
        self.skipped.insert(*dest);
        Ok(())
    }

    fn save(&mut self, ops: &[Inst], root: ValueId, home: u16) -> Result<(), String> {
        let [Inst::Cast { dest: bits, kind: Cast::Word, src, to: Ty::I64 },
             Inst::HomeStore { dest, home: slot, value }] = ops else { return Err(BAD.into()) };
        if *src != root || bits != value || *slot != home { return Err(BAD.into()); }
        self.skipped.extend([*bits, *dest]);
        Ok(())
    }

    fn zero(&mut self, ops: &[Inst], home: u16) -> Result<(), String> {
        let [Inst::Const { dest: zero, c: MirConst::I64(0) },
             Inst::HomeStore { dest, home: slot, value }] = ops else { return Err(BAD.into()) };
        if zero != value || home != *slot { return Err(BAD.into()); }
        self.skipped.extend([*zero, *dest]);
        Ok(())
    }

    fn release(&mut self, ops: &[Inst], root: ValueId, home: u16) -> Result<(), String> {
        let [pair @ .., Inst::RcDec { dest, src, guard: None }] = ops else { return Err(BAD.into()) };
        if *src != root { return Err(BAD.into()); }
        self.zero(pair, home)?;
        self.skipped.insert(*dest);
        Ok(())
    }

    fn clear(&mut self, op: &Inst, root: ValueId) -> Result<(), String> {
        let Inst::ClearWord { dest, value } = op else { return Err(BAD.into()) };
        if *value != root { return Err(BAD.into()); }
        self.clears.insert(*dest);
        Ok(())
    }
}

pub(super) fn check(
    f: &MirFunc, allocation: ValueId, header: BlockId, chain: &[ValueId],
) -> Result<HashSet<ValueId>, String> {
    if f.blocks.get(1).map(|b| b.id) != Some(header) { return Err(BAD.into()); }
    history(f, allocation, chain, None)
}

pub(super) fn factory(
    f: &MirFunc, seed: ValueId, allocation: ValueId, chain: &[ValueId],
) -> Result<HashSet<ValueId>, String> {
    history(f, allocation, chain, Some(seed))
}

fn history(
    f: &MirFunc, allocation: ValueId, chain: &[ValueId], factory_seed: Option<ValueId>,
) -> Result<HashSet<ValueId>, String> {
    let [entry, head, body, exit] = f.blocks.as_slice() else { return Err(BAD.into()) };
    let n = chain.len();
    if n == 0 || n > u16::MAX as usize || f.homes.len() != n + 1 {
        return Err(BAD.into());
    }
    let mut cleanup = Cleanup::default();
    let phis = head.insts.partition_point(|op| matches!(op, Inst::Phi { .. }));
    let seed = head.insts[..phis].iter().find_map(|op| match op {
        Inst::Phi { dest, ty: Ty::HeapRef, args } if *dest == chain[0] =>
            args.iter().find(|(pred, _)| *pred == entry.id).map(|&(_, v)| v),
        _ => None,
    }).ok_or(BAD)?;
    // A factory transfers one owner to its caller. Only additional
    // copies of that seed need retains. Until the header saves the seed
    // there is no cleanup home, so allow only constants in between.
    let factory = factory_seed.is_some();
    let copies = n - usize::from(factory);
    let (prefix, retains) = entry.insts.split_at(entry.insts.len().checked_sub(copies).ok_or(BAD)?);
    let produces = |op: &Inst, value| matches!(op,
        Inst::Call { dest, dest_hi: None, dest_more, .. }
            if *dest == value && dest_more.is_empty() && f.ty(value) == Ty::HeapRef);
    if let Some(expected) = factory_seed {
        if seed != expected { return Err(BAD.into()); }
        let at = prefix.iter().position(|op| produces(op, seed)).ok_or(BAD)?;
        if prefix[at+1..].iter().any(|op| !matches!(op, Inst::Const { .. })) {
            return Err(BAD.into());
        }
    }
    for op in retains { cleanup.retain(op, seed)?; }
    let saves = head.insts.get(phis..phis + 2 * n).ok_or(BAD)?;
    let drops = exit.insts.get(..3 * n).ok_or(BAD)?;
    for (i, &root) in chain.iter().enumerate() {
        let home = (i + 1) as u16;
        cleanup.save(&saves[2*i..2*i+2], root, home)?;
        cleanup.release(&drops[3*i..3*i+3], root, home)?;
    }

    // The previous oldest dies. Younger owners and the new allocation
    // transfer to the next header without a decrement or a second retain.
    let at = body.insts.iter().position(|op| if factory {
        produces(op, allocation)
    } else {
        matches!(op, Inst::Alloc { dest, .. } if *dest == allocation)
    }).ok_or(BAD)?;
    let mut registration = &body.insts[at+1..];
    if !factory {
        let (inc, rest) = registration.split_first().ok_or(BAD)?;
        cleanup.retain(inc, allocation)?;
        registration = rest;
    }
    let (save, rest) = registration.split_at_checked(2).ok_or(BAD)?;
    cleanup.save(save, allocation, 0)?;
    let at = rest.iter().position(|op| matches!(op, Inst::ClearWord { .. })).ok_or(BAD)?;
    cleanup.clear(&rest[at], chain[0])?;
    cleanup.release(rest.get(at+1..at+4).ok_or(BAD)?, chain[0], 1)?;
    let rest = &rest[at+4..];
    let (clears, rest) = rest.split_at_checked(n-1).ok_or(BAD)?;
    for (op, &root) in clears.iter().zip(&chain[1..]) { cleanup.clear(op, root)?; }
    let (tail, transfers) = rest.split_at(rest.len().checked_sub(2*n).ok_or(BAD)?);
    // Once the clear sequence starts there must be no more calls using a
    // released reference, including on the zero-iteration exit.
    for op in tail.iter().chain(&exit.insts[3*n..]) {
        if op.operands().iter().any(|&v| f.ty(v) == Ty::HeapRef) {
            return Err(BAD.into());
        }
    }
    for (i, pair) in transfers.chunks_exact(2).enumerate() {
        cleanup.zero(pair, if i+1 == n { 0 } else { (i+2) as u16 })?;
    }

    crate::cleanup::verify_cleanup(f, (0..=n as u16).collect())?;
    for block in &f.blocks {
        for op in &block.insts {
            if cleanup.skipped.contains(&op.dest()) { continue; }
            if matches!(op, Inst::HomeLoad { .. } | Inst::HomeStore { .. }
                | Inst::RcInc { .. } | Inst::RcDec { .. })
                || matches!(op, Inst::ClearWord { .. }) && !cleanup.clears.contains(&op.dest())
                || matches!(op, Inst::Cast { src, .. } if f.ty(*src) == Ty::HeapRef)
                || op.operands().iter().any(|v| cleanup.skipped.contains(v))
            {
                return Err(BAD.into());
            }
        }
        if block.term.as_ref().is_some_and(|term| term.uses().any(|v| cleanup.skipped.contains(&v))) {
            return Err(BAD.into());
        }
    }
    Ok(cleanup.skipped)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Label, MirAllocKind, Terminator};

    fn sample(n: u16) -> MirFunc {
        let mut f = MirFunc::new("carried");
        for i in 1..4 {
            let mut block = f.blocks[0].clone();
            block.id = BlockId(i);
            f.blocks.push(block);
        }
        f.types = vec![Ty::HeapRef; n as usize + 2];
        f.params = vec![ValueId(0)];
        let mut pad = crate::cleanup::single_drop();
        let mut next = (n as u32 + 2..).map(ValueId);
        let mut push = |b: usize, op| f.blocks[b].insts.push(op);
        for home in 0..=n {
            f.homes.push(Ty::I64);
            if home != 0 {
                let dest = ValueId(2 * home as u32 + 2);
                pad.blocks[0].insts.splice(0..0, [
                    Inst::HomeLoad { dest, home },
                    Inst::RcDec { dest: ValueId(dest.0 + 1), src: dest, guard: None },
                ]);
                push(0, Inst::RcInc { dest: next.next().unwrap(), src: ValueId(0), guard: None });
                let src = ValueId(home as u32 + 1);
                let newer = if home == n { ValueId(1) } else { ValueId(src.0 + 1) };
                push(1, Inst::Phi { dest: src, ty: Ty::HeapRef,
                    args: vec![(BlockId(0), ValueId(0)), (BlockId(2), newer)] });
            }
        }
        f.cleanup = Some(pad);
        push(2, Inst::Alloc { dest: ValueId(1), kind: MirAllocKind::Fn {
            target: Label(1), operand: 1, mask: 0,
        }, elems: vec![], kinds: 1 });
        push(2, Inst::RcInc { dest: next.next().unwrap(), src: ValueId(1), guard: None });
        for home in 0..=n {
            let b = if home == 0 { 2 } else { 1 };
            let bits = next.next().unwrap();
            push(b, Inst::Cast { dest: bits, src: ValueId(home as u32 + 1), kind: Cast::Word, to: Ty::I64 });
            push(b, Inst::HomeStore { dest: next.next().unwrap(), home, value: bits });
        }
        for b in [2, 3] {
            for home in (1..=n).chain((b == 2).then_some(0)) {
                let src = ValueId(home as u32 + 1);
                if b == 2 && home != 0 {
                    push(b, Inst::ClearWord { dest: next.next().unwrap(), value: src });
                }
                let zero = next.next().unwrap();
                push(b, Inst::Const { dest: zero, c: MirConst::I64(0) });
                push(b, Inst::HomeStore { dest: next.next().unwrap(), home, value: zero });
                if b == 3 || home == 1 {
                    push(b, Inst::RcDec { dest: next.next().unwrap(), src, guard: None });
                }
            }
        }
        f
    }

    fn rolling(n: u16) -> MirFunc {
        let mut f = sample(n);
        f.params.clear();
        let call = |dest| Inst::Call {
            dest, target: Label(4), dest_hi: None, dest_more: vec![], args: vec![],
        };
        // Replace one retain with the already-owned factory result.
        f.blocks[0].insts[0] = call(ValueId(0));
        f.blocks[0].insts.insert(1, Inst::Const { dest: ValueId(99), c: MirConst::I64(1) });
        f.blocks[2].insts[0] = call(ValueId(1));
        f.blocks[2].insts.remove(1);
        f
    }

    #[test]
    fn factory_calls_transfer_exactly_one_owner_each() {
        for n in [1, 2] {
            let mut f = rolling(n);
            let chain: Vec<_> = (2..n as u32 + 2).map(ValueId).collect();
            let validate = |f: &MirFunc| factory(f, ValueId(0), ValueId(1), &chain);
            let skipped = validate(&f).unwrap();
            for op in f.blocks.iter().flat_map(|b| &b.insts) {
                let keep = matches!(op, Inst::Call { .. } | Inst::Phi { .. } | Inst::ClearWord { .. })
                    || op.dest() == ValueId(99);
                assert_eq!(skipped.contains(&op.dest()), !keep);
            }
            assert!(factory(&f, ValueId(1), ValueId(0), &chain).is_err());
            for b in [0, 2] {
                let root = f.blocks[b].insts[0].dest();
                f.blocks[b].insts.insert(1, Inst::RcInc { dest: ValueId(100), src: root, guard: None });
                assert!(validate(&f).is_err());
                f.blocks[b].insts.remove(1);
            }
            if n == 2 {
                let inc = f.blocks[0].insts.pop().unwrap();
                assert!(validate(&f).is_err());
                f.blocks[0].insts.push(inc);
            }
            // A throwing operation could leak the seed before registration.
            f.blocks[0].insts[1] = Inst::Call {
                dest: ValueId(99), target: Label(2), dest_hi: None, dest_more: vec![], args: vec![],
            };
            assert!(validate(&f).is_err());
        }
    }

    #[test]
    fn erase_only_counted_bookkeeping() {
        for n in [1, 2] {
            let f = sample(n);
            let chain: Vec<_> = (2..n as u32 + 2).map(ValueId).collect();
            let skipped = check(&f, ValueId(1), BlockId(1), &chain).unwrap();
            for op in f.blocks.iter().flat_map(|b| &b.insts) {
                assert_eq!(skipped.contains(&op.dest()),
                    !matches!(op, Inst::Phi { .. } | Inst::Alloc { .. } | Inst::ClearWord { .. }));
            }
        }
    }

    #[test]
    fn reject_missing_wrong_or_observable_cleanup() {
        let mut f = sample(2);
        let rejected = |f: &MirFunc| assert!(check(f, ValueId(1), BlockId(1),
            &[ValueId(2), ValueId(3)]).is_err());
        for b in 0..4 {
            for i in 0..f.blocks[b].insts.len() {
                if matches!(f.blocks[b].insts[i], Inst::Phi { .. }) { continue; }
                let op = f.blocks[b].insts.remove(i);
                rejected(&f);
                f.blocks[b].insts.insert(i, op);
            }
        }
        for (b, i, replacement) in [
            (0, 0, Inst::RcInc { dest: ValueId(4), src: ValueId(1), guard: None }),
            (2, 4, Inst::ClearWord { dest: ValueId(20), value: ValueId(3) }),
            (2, 5, Inst::Const { dest: f.blocks[2].insts[5].dest(), c: MirConst::I64(1) }),
            (2, 7, Inst::RcDec { dest: ValueId(21), src: ValueId(3), guard: None }),
            (3, 1, Inst::HomeStore { dest: ValueId(22), home: 2, value: f.blocks[3].insts[0].dest() }),
        ] {
            let old = std::mem::replace(&mut f.blocks[b].insts[i], replacement);
            rejected(&f);
            f.blocks[b].insts[i] = old;
        }
        let leaked = f.blocks[3].insts[0].dest();
        f.blocks[3].term = Some(Terminator::Return { lo: Some(leaked), hi: None, more: vec![] });
        rejected(&f);
        f.blocks[3].term = None;
        f.cleanup.as_mut().unwrap().blocks[0].insts.pop();
        rejected(&f);
    }
}
