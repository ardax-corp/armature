//! A backedge advances a fixed history of borrowed environments. A ring
//! needs one more slot than the history so the body can still read the
//! oldest environment after constructing its replacement.
use compiler::native_mir::{
    BlockId, MirAllocKind, MirFunc, MirInst as Inst, MirTy as Ty, Terminator, ValueId,
};
use std::collections::{HashMap, HashSet};

/// Return the allocation, loop header and history phis from oldest to newest.
/// The callback and cleanup planners separately check uses and counted roots.
pub(super) fn plan(f: &MirFunc) -> Result<(ValueId, BlockId, Vec<ValueId>), String> {
    let (_, allocation, chain) = history(f, false)?;
    Ok((allocation, f.blocks[1].id, chain))
}

/// A factory supplies both the initial environment and each replacement.
/// Only the header phis may retain the seed after entry. A later use of
/// its original ID could observe a slot that has since been reused.
pub(super) fn factory(f: &MirFunc) -> Result<(ValueId, ValueId, Vec<ValueId>), String> {
    let (seed, allocation, chain) = history(f, true)?;
    let counted = !f.homes.is_empty() && f.cleanup.is_some();
    for block in &f.blocks {
        for inst in &block.insts {
            match inst {
                // Both incoming edges have already been checked by history.
                Inst::Phi { ty: Ty::HeapRef, .. } => continue,
                // The cleanup planner checks the exact number and placement
                // of retains for additional owners of a counted seed.
                Inst::RcInc { src, guard: None, .. }
                    if counted && block.id == f.entry && *src == seed => continue,
                _ => {}
            }
            if inst.operands().contains(&seed) {
                return Err(format!("{}: unexpected use of factory seed", f.name));
            }
        }
        if block.term.as_ref().is_some_and(|t| t.uses().any(|v| v == seed)) {
            return Err(format!("{}: escaping factory seed", f.name));
        }
    }
    Ok((seed, allocation, chain))
}

fn history(f: &MirFunc, factory: bool) -> Result<(ValueId, ValueId, Vec<ValueId>), String> {
    let bad = || format!("{}: unsupported loop-carried stack capture", f.name);
    let [entry, head, body, exit] = f.blocks.as_slice() else { return Err(bad()) };
    if f.entry != entry.id || [entry.id, head.id, body.id, exit.id] != [0, 1, 2, 3].map(BlockId)
        || entry.term != Some(Terminator::Jump { dest: head.id })
        || body.term != Some(Terminator::Jump { dest: head.id })
        || !matches!(head.term, Some(Terminator::Br { cond, taken, not_taken })
            if f.ty(cond) == Ty::Bool && taken == body.id && not_taken == exit.id)
        || !matches!(exit.term, Some(Terminator::Return { .. }))
    {
        return Err(bad());
    }

    let heap = |v: &ValueId| f.ty(*v) == Ty::HeapRef;
    let scalar = |v: &ValueId| matches!(f.ty(*v), Ty::I64 | Ty::F64 | Ty::Bool);
    let mut seed = if factory {
        if !f.params.iter().all(scalar) { return Err(bad()); }
        None
    } else {
        let mut seeds = f.params.iter().filter(|v| heap(v));
        let &v = seeds.next().ok_or_else(bad)?;
        if seeds.next().is_some() { return Err(bad()); }
        Some(v)
    };
    let mut alloc = None;
    let mut definitions: HashSet<_> = seed.into_iter().collect();
    let mut older = HashMap::new();
    for block in &f.blocks {
        for inst in &block.insts {
            // Include secondary results of calls and multiword instructions.
            for dest in inst.dests().filter(heap) {
                if !definitions.insert(dest) { return Err(bad()); }
                match inst {
                    Inst::Alloc { kind: MirAllocKind::Fn { .. }, elems, .. }
                        if !factory && block.id == body.id && alloc.is_none() && !elems.is_empty()
                            && !elems.iter().any(heap) => alloc = Some(dest),
                    Inst::Call { args, dest_hi: None, dest_more, .. }
                        if factory && dest_more.is_empty() && args.iter().all(scalar) =>
                    {
                        if block.id == entry.id && seed.is_none() {
                            seed = Some(dest);
                        } else if block.id == body.id && alloc.is_none() {
                            alloc = Some(dest);
                        } else {
                            return Err(bad());
                        }
                    }
                    Inst::Phi { ty: Ty::HeapRef, args, .. } if block.id == head.id => {
                        let [a, b] = args.as_slice() else { return Err(bad()) };
                        let (initial, back) = if a.0 == entry.id { (a, b) } else { (b, a) };
                        if initial.0 != entry.id || Some(initial.1) != seed || back.0 != body.id
                            || older.insert(back.1, dest).is_some()
                        {
                            return Err(bad());
                        }
                    }
                    _ => return Err(bad()),
                }
            }
        }
    }

    // Each backedge value has one consumer. Walking from the allocation
    // must visit every phi, excluding forks, detached cycles and aliases.
    let alloc = alloc.ok_or_else(bad)?;
    let mut chain = Vec::with_capacity(older.len());
    let mut cursor = alloc;
    while let Some(phi) = older.remove(&cursor) {
        chain.push(phi);
        cursor = phi;
    }
    if chain.is_empty() || !older.is_empty() { return Err(bad()); }
    chain.reverse();
    Ok((seed.ok_or_else(bad)?, alloc, chain))
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Label, MirBlock, MirConst};

    const SEED: ValueId = ValueId(0);
    const ALLOC: ValueId = ValueId(1);
    const OLD: ValueId = ValueId(2);
    const NEW: ValueId = ValueId(3);

    fn phi(dest: ValueId, back: ValueId) -> Inst {
        Inst::Phi {
            dest, ty: Ty::HeapRef, args: vec![(BlockId(2), back), (BlockId(0), SEED)],
        }
    }

    fn lag() -> MirFunc {
        let mut f = MirFunc::new("lag");
        f.params = vec![SEED, ValueId(4)];
        f.types = vec![Ty::HeapRef; 4];
        f.types.extend([Ty::Bool, Ty::I64]);
        f.ret_ty = Some(Ty::I64);
        f.blocks.extend((1..4).map(|i| MirBlock::new(BlockId(i))));
        f.blocks[0].insts.push(Inst::Const { dest: ValueId(5), c: MirConst::I64(7) });
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        // Instruction order is independent of the order in the history.
        f.blocks[1].insts = vec![phi(NEW, ALLOC), phi(OLD, NEW)];
        f.blocks[1].term = Some(Terminator::Br {
            cond: ValueId(4), taken: BlockId(2), not_taken: BlockId(3),
        });
        f.blocks[2].insts.push(Inst::Alloc {
            dest: ALLOC, kind: MirAllocKind::Fn { target: Label(9), operand: 65537, mask: 0 },
            elems: vec![ValueId(5)], kinds: 1,
        });
        f.blocks[2].term = Some(Terminator::Jump { dest: BlockId(1) });
        f.blocks[3].term = Some(Terminator::Return {
            lo: Some(ValueId(5)), hi: None, more: vec![],
        });
        f
    }

    fn make(dest: ValueId, arg: ValueId) -> Inst {
        Inst::Call {
            dest, target: Label(7), dest_hi: None, dest_more: vec![], args: vec![arg],
        }
    }

    fn rolling() -> MirFunc {
        let mut f = lag();
        f.params.remove(0);
        f.blocks[0].insts.push(make(SEED, ValueId(5)));
        f.blocks[2].insts[0] = make(ALLOC, ValueId(5));
        f
    }

    #[test]
    fn factory_seed_and_replacements_are_distinct_from_borrowed_captures() {
        let mut f = rolling();
        assert_eq!(factory(&f).unwrap(), (SEED, ALLOC, vec![OLD, NEW]));
        assert!(plan(&f).is_err());
        assert!(factory(&lag()).is_err());
        f.blocks[1].insts.pop();
        assert_eq!(factory(&f).unwrap(), (SEED, ALLOC, vec![NEW]));
        f.blocks[0].insts.pop();
        assert!(factory(&f).is_err());
    }

    #[test]
    fn reject_extra_heap_values_and_nonscalar_factory_inputs() {
        let extra = ValueId(6);
        let mut f = rolling();
        f.types.push(Ty::HeapRef);
        f.params.push(extra);
        assert!(factory(&f).is_err());
        f.params.pop();
        for i in 0..4 {
            f.blocks[i].insts.push(make(extra, ValueId(5)));
            assert!(factory(&f).is_err());
            f.blocks[i].insts.pop();
        }
        f.blocks[2].insts[0] = make(ALLOC, OLD);
        assert!(factory(&f).is_err());
        f.blocks[2].insts[0] = make(ALLOC, ValueId(5));
        f.blocks[0].insts[1] = make(SEED, ALLOC);
        assert!(factory(&f).is_err());
    }

    #[test]
    fn reject_seed_uses_outside_initial_edges_and_counted_entry_retains() {
        let mut f = rolling();
        f.types.push(Ty::Bool);
        let retain = Inst::RcInc { dest: ValueId(6), src: SEED, guard: None };
        f.blocks[0].insts.push(retain.clone());
        assert!(factory(&f).is_err());
        f.homes.push(Ty::I64);
        f.cleanup = Some(Box::new(MirFunc::new("pad")));
        // The separate cleanup proof validates the complete pad.
        factory(&f).unwrap();
        f.blocks[2].insts.push(retain);
        assert!(factory(&f).is_err());
        f.blocks[2].insts.pop();
        f.types.push(Ty::I64);
        f.blocks[2].insts.push(make(ValueId(7), SEED));
        assert!(factory(&f).is_err());
        f.blocks[2].insts.pop();
        f.blocks[3].term = Some(Terminator::Return { lo: Some(SEED), hi: None, more: vec![] });
        assert!(factory(&f).is_err());
    }

    #[test]
    fn order_by_backedge_links_and_accept_one_or_many() {
        let mut f = lag();
        assert_eq!(plan(&f).unwrap(), (ALLOC, BlockId(1), vec![OLD, NEW]));
        f.blocks[1].insts.pop();
        assert_eq!(plan(&f).unwrap().2, vec![NEW]);
        f.blocks[1].insts.clear();
        assert!(plan(&f).is_err());
    }

    #[test]
    fn reject_forks_detached_cycles_and_incorrect_seeds() {
        for back in [ALLOC, OLD, SEED, ValueId(5)] {
            let mut f = lag();
            f.blocks[1].insts[1] = phi(OLD, back);
            assert!(plan(&f).is_err());
        }
        let mut f = lag();
        f.blocks[1].insts[0] = phi(NEW, OLD);
        assert!(plan(&f).is_err());
        for invalid in [(BlockId(0), NEW), (BlockId(2), SEED), (BlockId(3), SEED)] {
            let mut f = lag();
            if let Inst::Phi { args, .. } = &mut f.blocks[1].insts[0] {
                args[1] = invalid;
            }
            assert!(plan(&f).is_err());
        }
    }

    #[test]
    fn reject_alternative_paths_and_misplaced_allocation() {
        for (index, target) in [(0, 2), (1, 1), (2, 2), (2, 0), (3, 1)] {
            let mut f = lag();
            f.blocks[index].term = Some(Terminator::Jump { dest: BlockId(target) });
            assert!(plan(&f).is_err());
        }
        let mut f = lag();
        let alloc = f.blocks[2].insts.pop().unwrap();
        f.blocks[1].insts.push(alloc);
        assert!(plan(&f).is_err());
    }

    #[test]
    fn no_other_heap_definitions_or_parameters() {
        let mut f = lag();
        let extra = ValueId(6);
        f.types.push(Ty::HeapRef);
        f.params.push(extra);
        assert!(plan(&f).is_err());
        f.params.pop();
        f.blocks[2].insts.push(Inst::Select {
            dest: extra, cond: ValueId(4), ty: Ty::HeapRef, then: OLD, els: NEW,
        });
        assert!(plan(&f).is_err());
        f.blocks[2].insts[1] = Inst::Call {
            dest: ValueId(7), target: Label(8), args: vec![],
            dest_hi: Some(extra), dest_more: vec![],
        };
        assert!(plan(&f).is_err());
    }
}
