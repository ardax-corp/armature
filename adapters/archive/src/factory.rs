//! A factory writes exactly one closure into its caller's output buffer.
//! Before the write only scalar computations and branches are allowed.
//! Afterwards the handle can travel through phi joins to a return.
use compiler::native_mir::{
    MirAllocKind, MirFunc, MirInst as Inst, MirTy as Ty, Terminator, ValueId,
};
use std::collections::{HashMap, HashSet};

#[derive(Default)]
pub(super) struct Info {
    pub targets: Vec<u32>,
    pub calls: Vec<u32>,
    pub skipped: HashSet<ValueId>,
    pub counted: Option<bool>,
}

const BAD: &str = "expected one captured allocation or forwarded factory call per path";

pub(super) fn check(f: &MirFunc) -> Result<Info, String> {
    let scalar = |v| matches!(f.ty(v), Ty::I64 | Ty::Bool | Ty::F64);
    if f.params.len() > 255 || f.params.iter().any(|&v| !scalar(v))
        || f.ret_ty != Some(Ty::HeapRef) || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
        || !f.homes.is_empty() || f.cleanup.is_some() || f.blocks.is_empty()
        || f.entry.index() != 0
    {
        return Err("expected a factory with scalar parameters and a function result".into());
    }
    let mut info = Info::default();
    let mut seen = HashSet::new();
    let mut incoming = HashMap::new();
    let mut degree = vec![0usize; f.blocks.len()];
    let mut outputs = Vec::with_capacity(f.blocks.len());

    // Preserve declaration order independently of the graph traversal.
    for (i, block) in f.blocks.iter().enumerate() {
        if block.id.index() != i { return Err(BAD.into()); }
        let mut out = None;
        let mut ops = block.insts.iter().peekable();
        while let Some(op) = ops.next() {
            if out.is_some() { return Err(BAD.into()); }
            match op {
                Inst::Alloc { dest, kind: MirAllocKind::Fn { target, .. }, elems, .. }
                    if !elems.is_empty() && elems.iter().all(|&v| scalar(v)) =>
                {
                    let counted = matches!(ops.peek(), Some(Inst::RcInc { src, guard: None, .. }) if src == dest);
                    if info.counted.replace(counted).is_some_and(|old| old != counted) {
                        return Err("inconsistent factory transfer retains".into());
                    }
                    if counted { info.skipped.insert(ops.next().unwrap().dest()); }
                    if seen.insert((false, target.0)) { info.targets.push(target.0); }
                    out = Some(*dest);
                }
                Inst::Call { dest, target, dest_hi: None, dest_more, args }
                    if dest_more.is_empty() && args.iter().all(|&v| scalar(v)) =>
                {
                    if seen.insert((true, target.0)) { info.calls.push(target.0); }
                    out = Some(*dest);
                }
                Inst::Phi { dest, ty: Ty::HeapRef, args } if !args.is_empty() => {
                    for &(pred, value) in args {
                        if incoming.insert((pred, block.id), value).is_some() {
                            return Err(BAD.into());
                        }
                    }
                    out = Some(*dest);
                }
                Inst::Const { .. } | Inst::Bin { .. } | Inst::Unary { .. } | Inst::Cmp { .. }
                | Inst::Cast { .. } | Inst::Phi { .. }
                    if scalar(op.dest()) && op.operands().into_iter().all(scalar) => {}
                _ => return Err(BAD.into()),
            }
        }
        if out.is_some_and(|v| f.ty(v) != Ty::HeapRef) { return Err(BAD.into()); }
        outputs.push(out);
        let term = block.term.as_ref().ok_or(BAD)?;
        match term {
            Terminator::Return { lo: Some(v), hi: None, more } if out == Some(*v) && more.is_empty() => {}
            Terminator::Jump { .. } => {}
            Terminator::Br { cond, taken, not_taken }
                if out.is_none() && f.ty(*cond) == Ty::Bool && taken != not_taken => {}
            _ => return Err(BAD.into()),
        }
        for dst in term.successors() {
            *degree.get_mut(dst.index()).ok_or(BAD)? += 1;
        }
    }

    // A handle crosses an edge iff it is precisely the corresponding
    // input to a join. This rules out lost writes and uninitialized arms
    // without enumerating paths. Visit from entry only, rejecting cycles
    // and unreachable blocks even when they have plausible return values.
    if degree[0] != 0 { return Err(BAD.into()); }
    for (block, &n) in f.blocks.iter().zip(&degree) {
        if let Some(Inst::Phi { ty: Ty::HeapRef, args, .. }) = block.insts.last()
            && args.len() != n
        {
            return Err(BAD.into());
        }
    }
    let mut work = vec![f.entry];
    let mut visited = 0;
    while let Some(id) = work.pop() {
        let block = &f.blocks[id.index()];
        let term = block.term.as_ref().ok_or(BAD)?;
        visited += 1;
        if !info.skipped.is_empty()
            && (block.insts.iter().any(|op| op.operands().iter().any(|v| info.skipped.contains(v)))
                || term.uses().any(|v| info.skipped.contains(&v)))
        {
            return Err("observable factory retain result".into());
        }
        for dst in term.successors() {
            if incoming.remove(&(id, dst)) != outputs[id.index()] { return Err(BAD.into()); }
            degree[dst.index()] -= 1;
            if degree[dst.index()] == 0 { work.push(dst); }
        }
    }
    if visited != f.blocks.len() || !incoming.is_empty() {
        return Err("expected a reachable acyclic factory graph".into());
    }
    Ok(info)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{BlockId, Label};

    fn choice(counted: bool, forward: bool) -> MirFunc {
        let mut f = MirFunc::new("choice");
        f.ret_ty = Some(Ty::HeapRef);
        f.params = vec![ValueId(0), ValueId(1)];
        f.types = vec![Ty::Bool, Ty::I64, Ty::HeapRef, Ty::HeapRef, Ty::HeapRef, Ty::Bool, Ty::Bool];
        for i in 1..=3 {
            let mut block = f.blocks[0].clone();
            block.id = BlockId(i);
            f.blocks.push(block);
        }
        f.blocks[0].term = Some(Terminator::Br {
            cond: ValueId(0), taken: BlockId(1), not_taken: BlockId(2),
        });
        for i in 1..=2 {
            let b = &mut f.blocks[i as usize];
            let dest = ValueId(i + 1);
            if forward {
                b.insts.push(Inst::Call {
                    dest, target: Label(90), args: vec![ValueId(1)], dest_hi: None, dest_more: vec![],
                });
            } else {
                b.insts.push(Inst::Alloc {
                    dest, kind: MirAllocKind::Fn { target: Label(10 - i), operand: 65537, mask: 0 },
                    elems: vec![ValueId(1)], kinds: 1,
                });
                if counted {
                    b.insts.push(Inst::RcInc { dest: ValueId(i + 4), src: dest, guard: None });
                }
            }
            b.term = Some(Terminator::Jump { dest: BlockId(3) });
        }
        f.blocks[3].insts.push(Inst::Phi {
            dest: ValueId(4), ty: Ty::HeapRef,
            args: vec![(BlockId(2), ValueId(3)), (BlockId(1), ValueId(2))],
        });
        f.blocks[3].term = Some(Terminator::Return {
            lo: Some(ValueId(4)), hi: None, more: vec![],
        });
        f
    }

    #[test]
    fn allocation_order_and_forwarding_survive_joins() {
        for counted in [true, false] {
            let mut f = choice(counted, false);
            let info = check(&f).unwrap();
            assert_eq!(info.targets, [9, 8]);
            assert!(info.calls.is_empty());
            assert_eq!(info.counted, Some(counted));
            assert_eq!(info.skipped.len(), if counted { 2 } else { 0 });
            f.blocks.pop();
            for i in 1..=2 {
                f.blocks[i].term = Some(Terminator::Return {
                    lo: Some(ValueId(i as u32 + 1)), hi: None, more: vec![],
                });
            }
            assert_eq!(check(&f).unwrap().targets, [9, 8]);
        }
        let info = check(&choice(false, true)).unwrap();
        assert!(info.targets.is_empty() && info.skipped.is_empty());
        assert_eq!(info.calls, [90]);
        assert_eq!(info.counted, None);
    }

    #[test]
    fn reject_missing_or_repeated_writes_cycles_and_wrong_sources() {
        let mut f = choice(false, false);
        f.blocks[1].insts.clear();
        assert!(check(&f).is_err());
        if let Inst::Phi { args, .. } = &mut f.blocks[3].insts[0] { args.pop(); }
        assert!(check(&f).is_err());
        let mut f = choice(false, true);
        let extra = f.blocks[2].insts[0].clone();
        f.blocks[1].insts.push(extra);
        assert!(check(&f).is_err());
        let mut f = choice(false, false);
        f.blocks[1].term = Some(Terminator::Jump { dest: BlockId(1) });
        assert!(check(&f).is_err());
        let mut f = choice(false, true);
        if let Inst::Phi { args, .. } = &mut f.blocks[3].insts[0] { args[0].1 = ValueId(2); }
        assert!(check(&f).is_err());
        let mut f = choice(true, false);
        f.blocks[2].insts.pop();
        assert!(check(&f).is_err());
        let mut f = choice(false, true);
        f.types[2] = Ty::I64;
        assert!(check(&f).is_err());
    }

    #[test]
    fn forbid_observable_retains_selects_and_overwide_signatures() {
        let mut f = choice(true, false);
        if let Inst::Alloc { elems, .. } = &mut f.blocks[2].insts[0] {
            elems[0] = ValueId(5);
        }
        assert!(check(&f).is_err());
        let mut f = choice(false, false);
        f.types.push(Ty::I64);
        f.blocks[0].insts.push(Inst::Select {
            dest: ValueId(7), ty: Ty::I64, cond: ValueId(0), then: ValueId(1), els: ValueId(1),
        });
        assert!(check(&f).is_err());
        f.blocks[0].insts.clear();
        f.params.resize(256, ValueId(1));
        assert!(check(&f).is_err());
    }
}
