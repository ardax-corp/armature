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
    let mut seeds = f.params.iter().filter(|v| heap(v));
    let &seed = seeds.next().ok_or_else(bad)?;
    if seeds.next().is_some() { return Err(bad()); }

    let mut alloc = None;
    let mut definitions = HashSet::from([seed]);
    let mut older = HashMap::new();
    for block in &f.blocks {
        for inst in &block.insts {
            // Include secondary results of calls and multiword instructions.
            for dest in inst.dests().filter(heap) {
                if !definitions.insert(dest) { return Err(bad()); }
                match inst {
                    Inst::Alloc { kind: MirAllocKind::Fn { .. }, elems, .. }
                        if block.id == body.id && alloc.is_none() && !elems.is_empty()
                            && !elems.iter().any(heap) => alloc = Some(dest),
                    Inst::Phi { ty: Ty::HeapRef, args, .. } if block.id == head.id => {
                        let [a, b] = args.as_slice() else { return Err(bad()) };
                        let (initial, back) = if a.0 == entry.id { (a, b) } else { (b, a) };
                        if *initial != (entry.id, seed) || back.0 != body.id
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
    Ok((alloc, head.id, chain))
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
