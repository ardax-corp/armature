//! Split scalar work at the end of a block without changing its enclosing frame.
//! The host owns the prefix, its effects, and the original return protocol.
use compiler::native_mir::{BlockId, MirFunc, MirInst, MirTy, NativeBody, Terminator, ValueId};

#[derive(Debug)]
pub struct ReturnTail {
    pub block: BlockId,
    /// First instruction replaced by the call, inclusive.
    pub start: usize,
    /// Caller values in private parameter order, ordered by first use.
    pub inputs: Vec<ValueId>,
    /// Single-block implementation suitable for [crate::compile_package_results].
    pub body: NativeBody,
    /// Dense implementation ID to original caller ID, including parameters.
    /// Translate every checked site through this table before reporting it.
    pub original: Vec<ValueId>,
}

/// One scalar result is written back before the original terminator runs.
/// All other values defined by the replaced instructions stay private.
#[derive(Debug)]
pub struct BlockTail {
    pub output: ValueId,
    pub tail: ReturnTail,
}

fn scalar(t: MirTy) -> bool {
    matches!(t, MirTy::I64 | MirTy::Bool)
}

fn supported(f: &MirFunc, op: &MirInst) -> bool {
    matches!(op, MirInst::Const { .. } | MirInst::Bin { .. } | MirInst::Unary { .. }
        | MirInst::Cast { .. } | MirInst::Cmp { .. } | MirInst::Select { .. })
        && scalar(f.ty(op.dest()))
        && op.operands().into_iter().all(|v| scalar(f.ty(v)))
        && (crate::typed::live_calls::safe_inst(f, op) || crate::checked_site(f, op).is_some())
}

// Include edge and phi uses when checking for escapes, even in dead code.
// A use before the definition in the same block is external to the run.
fn external_uses(f: &MirFunc) -> Vec<bool> {
    let mut external = vec![false; f.types.len()];
    let mut defined = vec![None; f.types.len()];
    for b in &f.blocks {
        for op in &b.insts {
            for v in op.operands() {
                if defined[v.index()] != Some(b.id) { external[v.index()] = true; }
            }
            for d in op.dests() { defined[d.index()] = Some(b.id); }
        }
        if let Some(term) = &b.term {
            for v in term.uses() {
                if defined[v.index()] != Some(b.id) { external[v.index()] = true; }
            }
            for v in term.binds() { external[v.index()] = true; }
        }
    }
    external
}

/// Extract return suffixes in layout order. `min_ops` counts nonconstants.
/// A suffix is never empty. A live-in return word is passed even when the
/// only work in the suffix is a checked operation whose result is unused.
/// The host must preserve entry/loop polls, stack checks and normal exit
/// handling, and skip blocks requiring tail transfer or instrumentation.
pub fn return_tails(body: &NativeBody, min_ops: usize) -> Result<Vec<ReturnTail>, String> {
    extract(body, min_ops, false, |_, tail| tail)
}

/// As [return_tails], with an output ID. With `include_edges`, also
/// extract a branch condition or one scalar value
/// flowing out through a jump. Write the result to [BlockTail::output]
/// before executing the *original* edge moves, polls and terminator.
/// Never call the kernel on a path that skips its instructions.
pub fn block_tails(body: &NativeBody, min_ops: usize, include_edges: bool) -> Result<Vec<BlockTail>, String> {
    extract(body, min_ops, include_edges, |output, tail| BlockTail { output, tail })
}

fn extract<T>(
    body: &NativeBody, min_ops: usize, edges: bool,
    wrap: impl Fn(ValueId, ReturnTail) -> T,
) -> Result<Vec<T>, String> {
    let f = &body.mir;
    if f.debug_keep || f.keep_lines || f.opaque_words || f.emit_refusal.is_some()
        || f.cleanup.is_some() || !f.homes.is_empty() || f.home_base.is_some()
        || f.wait_owners.is_some()
    {
        return Err("return tails require ordinary frames without instrumentation or cleanup".into());
    }
    let mut tails = Vec::new();
    let single = f.ret_ty.is_some_and(scalar) && f.ret_hi_ty.is_none() && f.ret_more_tys.is_empty();
    let candidate = |term: &Option<Terminator>| match term {
        Some(Terminator::Return { .. }) => single,
        Some(Terminator::Br { .. } | Terminator::Jump { .. }) => edges,
        _ => false,
    };
    // Avoid verifier and scratch space costs for small blocks.
    if !f.blocks.iter().any(|b| candidate(&b.term) && b.insts.len() >= min_ops.max(1)) {
        return Ok(tails);
    }
    f.verify()?;
    f.verify_dominance()?;
    let external = external_uses(f);
    // Reuse a single index for all return blocks. Clear only touched slots.
    let mut dense = vec![None; f.types.len()];
    for b in &f.blocks {
        if !candidate(&b.term) || b.insts.len() < min_ops.max(1) { continue; }
        let mut start = b.insts.iter().rposition(|op| !supported(f, op)).map_or(0, |i| i + 1);
        let lo = match &b.term {
            Some(Terminator::Return { lo: Some(lo), hi: None, more })
                if more.is_empty() && Some(f.ty(*lo)) == f.ret_ty => *lo,
            Some(Terminator::Br { cond, .. }) if f.ty(*cond) == MirTy::Bool => *cond,
            Some(Terminator::Jump { .. }) => {
                // A backedge can carry several phi inputs. Keep every
                // earlier escaping definition in the host, including
                // induction variables computed before the accumulator.
                let Some(last) = b.insts[start..].iter().rev()
                    .find(|op| external[op.dest().index()]) else { continue };
                last.dest()
            }
            _ => continue,
        };
        if let Some(i) = b.insts[start..].iter().rposition(|op|
            external[op.dest().index()] && op.dest() != lo)
        {
            start += i + 1;
        }
        let run = &b.insts[start..];
        if run.is_empty() || run.len() < min_ops
            || run.iter().filter(|op| !matches!(op, MirInst::Const { .. })).count() < min_ops
            || (matches!(b.term, Some(Terminator::Br { .. })) && !run.iter().any(|op| op.dest() == lo))
        {
            continue;
        }

        // Mark local definitions before collecting distinct live-ins. All
        // operands have been checked for dominance in the original body.
        for op in run { dense[op.dest().index()] = Some(ValueId(0)); }
        let mut inputs = Vec::new();
        for v in run.iter().flat_map(MirInst::operands).chain([lo]) {
            if dense[v.index()].is_none() {
                dense[v.index()] = Some(ValueId(0));
                inputs.push(v);
            }
        }
        if inputs.len() > 256 {
            for id in inputs.into_iter().chain(run.iter().map(MirInst::dest)) {
                dense[id.index()] = None;
            }
            continue;
        }
        let original: Vec<_> = inputs.iter().copied().chain(run.iter().map(MirInst::dest)).collect();
        for (i, v) in original.iter().enumerate() {
            dense[v.index()] = Some(ValueId(u32::try_from(i).map_err(|_| "too many tail values")?));
        }
        let rename = |v: ValueId| dense[v.index()].expect("indexed suffix value");
        let mut g = MirFunc::new(format!("return_{}", b.id.0));
        g.params = inputs.iter().copied().map(rename).collect();
        g.types = original.iter().map(|&v| f.ty(v)).collect();
        g.ret_ty = Some(f.ty(lo));
        g.blocks[0].insts = run.to_vec();
        for op in &mut g.blocks[0].insts {
            op.rewrite_values(rename);
            op.rewrite_dests(rename);
        }
        g.blocks[0].term = Some(Terminator::Return { lo: Some(rename(lo)), hi: None, more: vec![] });
        let body = NativeBody { name: g.name.clone(), entry: None, mir: g };
        for v in &original { dense[v.index()] = None; }
        tails.push(wrap(lo, ReturnTail { block: b.id, start, inputs, body, original }));
    }
    Ok(tails)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{MirBinOp, MirBlock, MirCmpOp, MirConst, MirUnaryOp, ValueId as V};

    fn ret(v: ValueId) -> Option<Terminator> {
        Some(Terminator::Return { lo: Some(v), hi: None, more: vec![] })
    }

    fn sample() -> NativeBody {
        let mut f = MirFunc::new("score");
        f.ret_ty = Some(MirTy::I64);
        f.params = vec![V(7), V(2), V(4)];
        f.types = vec![MirTy::I64; 12];
        f.types[7] = MirTy::HeapRef;
        f.blocks[0].insts = vec![
            MirInst::Index { dest: V(10), array: V(7), index: V(2), unchecked: false },
            MirInst::Const { dest: V(6), c: MirConst::I64(5) },
            MirInst::Bin { dest: V(11), ty: MirTy::I64, op: MirBinOp::Add, lhs: V(10), rhs: V(6) },
            MirInst::Bin { dest: V(0), ty: MirTy::I64, op: MirBinOp::Div, lhs: V(11), rhs: V(4) },
            MirInst::Bin { dest: V(1), ty: MirTy::I64, op: MirBinOp::Xor, lhs: V(0), rhs: V(10) },
        ];
        f.blocks[0].term = ret(V(1));
        NativeBody { name: f.name.clone(), entry: None, mir: f }
    }

    #[test]
    fn checked_sites_and_operands_return_to_their_original_ids() {
        let source = sample();
        assert!(return_tails(&source, 4).unwrap().is_empty());
        let tails = return_tails(&source, 3).unwrap();
        assert_eq!(tails.len(), 1);
        let t = &tails[0];
        assert_eq!((t.block, t.start), (BlockId(0), 1));
        assert_eq!(t.inputs, [V(10), V(4)]);
        assert_eq!(t.original, [V(10), V(4), V(6), V(11), V(0), V(1)]);
        assert_eq!(t.body.mir.params, [V(0), V(1)]);
        assert_eq!(t.body.mir.types.len(), 6);
        let sites = crate::eligible(&t.body, crate::Mode::Results).unwrap();
        assert_eq!(sites.iter().map(|s| t.original[s.index()]).collect::<Vec<_>>(), [V(11), V(0)]);
        let mut block = t.body.mir.blocks[0].clone();
        let rename = |id: ValueId| t.original[id.index()];
        for op in &mut block.insts {
            op.rewrite_dests(rename);
            op.rewrite_values(rename);
        }
        block.term.as_mut().unwrap().rewrite_values(rename);
        assert_eq!(block.insts, source.mir.blocks[0].insts[1..]);
        assert_eq!(block.term, source.mir.blocks[0].term);
    }

    #[test]
    fn inputs_are_independent_across_returns_and_include_the_return_word() {
        let mut f = MirFunc::new("branches");
        f.ret_ty = Some(MirTy::Bool);
        f.params = vec![V(0), V(1), V(2)];
        f.types = vec![MirTy::Bool, MirTy::I64, MirTy::I64, MirTy::I64, MirTy::Bool];
        f.blocks[0].term = Some(Terminator::Br { cond: V(0), taken: BlockId(1), not_taken: BlockId(2) });
        let mut left = MirBlock::new(BlockId(1));
        left.insts.push(MirInst::Unary { dest: V(3), op: MirUnaryOp::Neg, src: V(2) });
        left.term = ret(V(0));
        let mut right = MirBlock::new(BlockId(2));
        right.insts.push(MirInst::Cmp {
            dest: V(4), ty: MirTy::I64, op: MirCmpOp::Le, lhs: V(1), rhs: V(2),
        });
        right.term = ret(V(4));
        f.blocks.extend([left, right]);
        let source = NativeBody { name: f.name.clone(), entry: None, mir: f };
        let tails = return_tails(&source, 1).unwrap();
        assert_eq!(tails.len(), 2);
        assert_eq!(tails[0].original, [V(2), V(0), V(3)]);
        assert_eq!(tails[0].body.mir.blocks[0].term, ret(V(1)));
        assert_eq!(tails[1].original, [V(1), V(2), V(4)]);
        for tail in tails { crate::eligible(&tail.body, crate::Mode::Results).unwrap(); }
    }

    #[test]
    fn unreachable_uses_cannot_escape_a_replaced_definition() {
        let mut body = sample();
        let mut dead = MirBlock::new(BlockId(1));
        dead.term = ret(V(11));
        body.mir.blocks.push(dead);
        assert!(external_uses(&body.mir)[11]);
        assert!(return_tails(&body, 1).is_err());
    }

    #[test]
    fn branch_keeps_other_live_values_and_uses_the_condition_type() {
        let mut f = MirFunc::new("pick");
        f.ret_ty = Some(MirTy::I64);
        f.params = vec![V(0), V(1)];
        f.types = vec![MirTy::I64; 4];
        f.types.push(MirTy::Bool);
        f.blocks[0].insts = vec![
            MirInst::Bin { dest: V(2), ty: MirTy::I64, op: MirBinOp::Add, lhs: V(0), rhs: V(1) },
            MirInst::Bin { dest: V(3), ty: MirTy::I64, op: MirBinOp::Sub, lhs: V(2), rhs: V(1) },
            MirInst::Cmp { dest: V(4), ty: MirTy::I64, op: MirCmpOp::Le, lhs: V(3), rhs: V(0) },
        ];
        f.blocks[0].term = Some(Terminator::Br { cond: V(4), taken: BlockId(1), not_taken: BlockId(2) });
        for (i, id) in [(1, V(2)), (2, V(1))] {
            let mut arm = MirBlock::new(BlockId(i));
            arm.term = ret(id);
            f.blocks.push(arm);
        }
        let body = NativeBody { name: f.name.clone(), entry: None, mir: f };
        assert!(return_tails(&body, 2).unwrap().is_empty());
        assert!(block_tails(&body, 3, true).unwrap().is_empty());
        let blocks = block_tails(&body, 2, true).unwrap();
        assert_eq!(blocks.len(), 1);
        assert_eq!(blocks[0].output, V(4));
        let tail = &blocks[0].tail;
        assert_eq!(tail.start, 1);
        assert_eq!(tail.inputs, [V(2), V(1), V(0)]);
        assert_eq!(tail.body.mir.ret_ty, Some(MirTy::Bool));
        let sites = crate::eligible(&tail.body, crate::Mode::Results).unwrap();
        assert_eq!(tail.original[sites[0].index()], V(3));
    }

    #[test]
    fn loop_backedge_writes_only_the_last_carried_value() {
        let mut f = MirFunc::new("carry");
        f.params = vec![V(0), V(1)];
        f.types = vec![MirTy::I64; 7];
        f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
        let mut b = MirBlock::new(BlockId(1));
        b.insts = vec![
            MirInst::Phi { dest: V(2), ty: MirTy::I64, args: vec![(BlockId(0), V(0)), (BlockId(1), V(4))] },
            MirInst::Phi { dest: V(3), ty: MirTy::I64, args: vec![(BlockId(0), V(1)), (BlockId(1), V(6))] },
            MirInst::Bin { dest: V(4), ty: MirTy::I64, op: MirBinOp::Add, lhs: V(2), rhs: V(0) },
            MirInst::Bin { dest: V(5), ty: MirTy::I64, op: MirBinOp::Xor, lhs: V(4), rhs: V(3) },
            MirInst::Bin { dest: V(6), ty: MirTy::I64, op: MirBinOp::Mul, lhs: V(5), rhs: V(1) },
        ];
        b.term = Some(Terminator::Jump { dest: BlockId(1) });
        f.blocks.push(b);
        let body = NativeBody { name: f.name.clone(), entry: None, mir: f };
        assert!(block_tails(&body, 3, true).unwrap().is_empty());
        let blocks = block_tails(&body, 2, true).unwrap();
        assert_eq!(blocks.len(), 1);
        assert_eq!(blocks[0].output, V(6));
        let tail = &blocks[0].tail;
        assert_eq!((tail.block, tail.start), (BlockId(1), 3));
        assert_eq!(tail.inputs, [V(4), V(3), V(1)]);
        assert_eq!(tail.body.mir.ret_ty, Some(MirTy::I64));
        crate::eligible(&tail.body, crate::Mode::Results).unwrap();
    }

    #[test]
    fn rejects_special_frames_and_invalid_dataflow() {
        let mut body = sample();
        body.mir.keep_lines = true;
        assert!(return_tails(&body, 1).is_err());
        body.mir.keep_lines = false;
        body.mir.opaque_words = true;
        assert!(return_tails(&body, 1).is_err());
        body.mir.opaque_words = false;
        body.mir.homes.push(MirTy::I64);
        assert!(return_tails(&body, 1).is_err());
        body.mir.homes.clear();
        body.mir.blocks[0].insts.swap(2, 3);
        assert!(return_tails(&body, 1).is_err());
    }
}
