//! Extract a private scalar implementation after direct calls or borrowed reads.
//! The host retains the original entry, all call sites and their ABI checks.
use compiler::native_mir::{MirFunc, MirInst, MirTy, NativeBody, Terminator, ValueId};

/// Leading direct calls and the scalar literals before or between them.
/// The wrapper emits these in order. The slice ends at the last call, so
/// trailing literals stay entirely in the continuation.
pub fn continuation_prefix(f: &MirFunc) -> &[MirInst] {
    scan_prefix(f, false, false)
}

/// Candidate instructions retained in the wrapper for a compact continuation.
/// Includes scalar computations up through the final leading direct call.
/// This is a syntactic scan. The producer verifies the MIR and checks each
/// operation before admitting the split.
pub fn selected_prefix(f: &MirFunc) -> &[MirInst] {
    scan_prefix(f, true, false)
}

/// As [selected_prefix], also accepting checked field, element and length
/// reads from borrowed parameters. A read prefix never includes a call.
/// Execute even unused reads because they can fail at the original site.
pub fn projected_prefix(f: &MirFunc) -> &[MirInst] {
    scan_prefix(f, true, true)
}

fn borrowed_source(op: &MirInst) -> Option<ValueId> {
    match op {
        MirInst::ProductLoad { object, .. } => Some(*object),
        MirInst::Index { array, .. } | MirInst::ArrayLen { array, .. } => Some(*array),
        _ => None,
    }
}

fn scan_prefix(f: &MirFunc, compact: bool, reads: bool) -> &[MirInst] {
    let Some(entry) = f.blocks.first() else { return &[] };
    if f.entry.index() != 0 { return &[]; }
    let mut end = 0;
    let mut reading = false;
    for (i, op) in entry.insts.iter().enumerate() {
        match op {
            MirInst::Call { .. } if !reading => end = i + 1,
            _ if reads && (reading || end == 0) && borrowed_source(op).is_some() => {
                reading = true;
                end = i + 1;
            }
            MirInst::Const { dest, c } if f.types.get(dest.index()) == Some(&c.ty()) => {}
            MirInst::Cast { dest, kind, src, to } if compact
                && f.types.get(dest.index()) == Some(to)
                && f.types.get(src.index()).is_some_and(|&from|
                    crate::typed::inline_cast(*kind, from, *to).is_some()) => {}
            MirInst::Bin { .. } | MirInst::Cmp { .. } | MirInst::Unary { .. }
                | MirInst::Select { .. } if compact => {}
            _ => break,
        }
    }
    &entry.insts[..end]
}

/// Split off the calls in [continuation_prefix], keeping all literals in
/// the body. Pass original arguments, then *every* result of those calls in
/// instruction and field order, to the returned body. The host must verify
/// the callees and execute each call exactly once, in order, before entering
/// the continuation. The poll and result ABI rules of [crate::compile_package_results]
/// apply to the continuation, including its optional final output pointer.
pub fn package_continuation(body: &NativeBody) -> Result<NativeBody, String> {
    prepare(body).map(|(tail, _)| tail)
}

pub(super) fn prepare(body: &NativeBody) -> Result<(NativeBody, Vec<ValueId>), String> {
    split(body, continuation_prefix(&body.mir), false)
}

pub(super) fn prepare_compact(body: &NativeBody) -> Result<(NativeBody, Vec<ValueId>), String> {
    split(body, selected_prefix(&body.mir), true)
}

pub(super) fn prepare_projected(body: &NativeBody) -> Result<(NativeBody, Vec<ValueId>), String> {
    split(body, projected_prefix(&body.mir), true)
}

// Only the wrapper reads prefix operands. Mark uses in the remaining
// instructions and terminators, including phi inputs from every predecessor.
// This pass runs on verified MIR, with one bit of scratch per value ID.
fn compact_params(
    f: &MirFunc, prefix_len: usize, inputs: impl Iterator<Item = ValueId>,
) -> Result<Vec<ValueId>, String> {
    let mut used = vec![0u64; f.types.len().div_ceil(64)];
    let mut mark = |v: ValueId| used[v.index() / 64] |= 1 << (v.index() % 64);
    for block in &f.blocks {
        let start = if block.id == f.entry { prefix_len } else { 0 };
        for op in &block.insts[start..] {
            match op {
                // Avoid materializing a large operand list at a join.
                MirInst::Phi { args, .. } => {
                    for &(_, v) in args { mark(v); }
                }
                _ => op.operands().into_iter().for_each(&mut mark),
            }
        }
        if let Some(term) = &block.term { term.uses().for_each(&mut mark); }
    }
    let mut params = Vec::new();
    for v in inputs {
        if used[v.index() / 64] & (1 << (v.index() % 64)) != 0 {
            if params.len() == 256 { return Err("continuation exceeds 256 arguments".into()); }
            params.push(v);
        }
    }
    Ok(params)
}

fn split(body: &NativeBody, prefix: &[MirInst], compact: bool) -> Result<(NativeBody, Vec<ValueId>), String> {
    let f = &body.mir;
    let entry = f.blocks.first().ok_or("missing continuation entry")?;
    let direct = |op: &MirInst| matches!(op, MirInst::Call { .. });
    let reads = prefix.last().and_then(borrowed_source).is_some();
    if prefix.is_empty() {
        return Err("expected leading direct calls in block zero".into());
    }
    if prefix.len() == entry.insts.len() && matches!(entry.term, Some(Terminator::Return { .. })) {
        return Err(if reads { "no work after borrowed reads" } else { "no work after leading calls" }.into());
    }
    // Reject ineligible callers before copying their MIR.
    if f.cleanup.is_some() || !f.homes.is_empty() || f.home_base.is_some()
        || f.opaque_words || f.wait_owners.is_some() || !f.region_calls.is_empty()
    {
        return Err("continuation requires ordinary scalar frame and calls".into());
    }
    if f.blocks.iter().flat_map(|b| &b.insts).skip(prefix.len())
        .any(|op| direct(op) || matches!(op, MirInst::CallIndirect { .. }))
    {
        return Err("additional call after entry prefix".into());
    }
    let literal = |op: &MirInst| matches!(op, MirInst::Const { .. });
    let results = || prefix.iter().filter(|op| !literal(op)).flat_map(MirInst::dests);
    if !compact && f.params.len() + results().count() > 256 {
        return Err("continuation exceeds 256 arguments".into());
    }
    f.verify()?;
    let scalar = crate::typed::live_calls::scalar;
    // Optimized MIR can retain unused type slots. Only actual definitions
    // (parameters included) participate in the caller's scalar dataflow.
    if !f.ret_ty.is_some_and(scalar) || f.ret_hi_ty.is_some_and(|t| !scalar(t))
        || !f.ret_more_tys.iter().copied().all(scalar)
        || f.params.iter().any(|&v| !scalar(f.ty(v))
            && !(reads && f.ty(v) == MirTy::HeapRef))
        || f.blocks.iter().flat_map(|b| &b.insts).flat_map(MirInst::dests).any(|v| !scalar(f.ty(v)))
    {
        return Err("continuation requires scalar arguments, results and locals".into());
    }
    // Check the original uses before turning any definition into a parameter.
    f.verify_dominance()?;
    let params = if compact {
        // These computations will no longer be visible to the ordinary
        // leaf verifier. Apply the same scalar and checked operation rules.
        for op in prefix {
            if let Some(source) = borrowed_source(op) {
                if !reads || !f.params.contains(&source) || f.ty(source) != MirTy::HeapRef {
                    return Err("read requires a borrowed object parameter".into());
                }
                match op {
                    MirInst::Index { index, .. } if f.ty(*index) != MirTy::I64 =>
                        return Err("array index must be an integer".into()),
                    MirInst::ArrayLen { dest, .. } if f.ty(*dest) != MirTy::I64 =>
                        return Err("array length must be an integer".into()),
                    _ => {}
                }
                continue;
            }
            if !direct(op) && !crate::typed::live_calls::safe_inst(f, op)
                && crate::checked_site(f, op).is_none()
            {
                return Err(format!("unsupported scalar prefix operation at {}", op.dest()));
            }
        }
        Some(compact_params(f, prefix.len(), f.params.iter().copied().chain(results()))?)
    } else {
        None
    };
    let mut tail = body.clone();
    tail.entry = None;
    let g = &mut tail.mir;
    if let Some(params) = params {
        g.params = params;
    } else {
        g.params.extend(results());
    }
    // Constants can also feed the suffix. Rematerialize them under their
    // original IDs instead of adding redundant ABI arguments.
    let mut remaining = prefix.len();
    g.blocks[0].insts.retain(|op| {
        if remaining == 0 { return true; }
        remaining -= 1;
        literal(op)
    });
    // The host still sees the original hints. No loads survive in a
    // scalar continuation, even when their destinations become parameters.
    g.invariant_loads.clear();
    g.byte_loads.clear();
    g.prefetch_loads.clear();
    g.pure_calls.clear();
    g.steady_calls.clear();
    g.tail_targets.clear();
    // This also budgets the hidden output pointer on checked and wide returns.
    let sites = crate::eligible(&tail, crate::Mode::Results)?;
    Ok((tail, sites))
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Label, MirBinOp, MirConst, MirTy};

    #[test]
    fn only_scalar_fields_cross_the_private_abi() {
        let mut f = MirFunc::new("fields");
        f.params = vec![ValueId(0), ValueId(1)];
        f.types = vec![MirTy::HeapRef, MirTy::I64, MirTy::I64, MirTy::I64];
        f.ret_ty = Some(MirTy::I64);
        f.blocks[0].insts = vec![
            MirInst::ProductLoad { object: ValueId(0), slot: 1, dest: ValueId(2) },
            MirInst::Bin { dest: ValueId(3), op: MirBinOp::Add, ty: MirTy::I64, lhs: ValueId(2), rhs: ValueId(1) },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(3)), hi: None, more: vec![] });
        let mut body = NativeBody { name: f.name.clone(), entry: None, mir: f };
        assert!(selected_prefix(&body.mir).is_empty());
        assert_eq!(projected_prefix(&body.mir).len(), 1);
        let (tail, sites) = prepare_projected(&body).unwrap();
        assert_eq!(tail.mir.params, [ValueId(1), ValueId(2)]);
        assert_eq!(sites, [ValueId(3)]);
        assert!(prepare_compact(&body).is_err());
        body.mir.types[2] = MirTy::HeapRef;
        assert!(prepare_projected(&body).is_err());
        body.mir.types[2] = MirTy::I64;
        body.mir.blocks[0].insts.insert(1, MirInst::Call {
            target: Label(4), args: vec![], dest: ValueId(4), dest_hi: None, dest_more: vec![],
        });
        body.mir.types.push(MirTy::I64);
        assert!(prepare_projected(&body).is_err());
    }

    #[test]
    fn host_keeps_bounds_checks_even_for_unused_reads() {
        let mut f = MirFunc::new("reads");
        let v = ValueId;
        f.params = vec![v(0), v(1)];
        f.types = vec![MirTy::I64; 6];
        f.types[0] = MirTy::HeapRef;
        f.ret_ty = Some(MirTy::I64);
        f.byte_loads.insert(v(4));
        f.blocks[0].insts = vec![
            MirInst::Index { dest: v(2), array: v(0), index: v(1), unchecked: false },
            MirInst::ArrayLen { dest: v(3), array: v(0) },
            MirInst::Index { dest: v(4), array: v(0), index: v(1), unchecked: true },
            MirInst::Bin { dest: v(5), op: MirBinOp::Add, ty: MirTy::I64, lhs: v(3), rhs: v(4) },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(v(5)), hi: None, more: vec![] });
        let mut body = NativeBody { name: f.name.clone(), entry: None, mir: f };
        assert_eq!(projected_prefix(&body.mir), &body.mir.blocks[0].insts[..3]);
        assert!(selected_prefix(&body.mir).is_empty());
        let (tail, sites) = prepare_projected(&body).unwrap();
        assert_eq!(tail.mir.params, [v(3), v(4)]);
        assert_eq!(sites, [v(5)]);
        assert!(tail.mir.byte_loads.is_empty());
        assert!(body.mir.byte_loads.contains(&v(4)));
        for arch in ["x86_64", "aarch64", "riscv64", "riscv64+v"] {
            let batch = crate::compile_projected_bodies(std::slice::from_ref(&body), &[0], arch, true).unwrap();
            let selected = batch[0].as_ref().unwrap();
            assert_eq!(selected.inputs.as_deref(), Some([v(3), v(4)].as_slice()));
            assert_eq!(selected.leaf.sites, sites);
        }
        // The unused destination may still carry an ownership obligation.
        body.mir.types[2] = MirTy::HeapRef;
        assert!(prepare_projected(&body).is_err());
        body.mir.types[2] = MirTy::I64;
        body.mir.types[1] = MirTy::F64;
        assert!(prepare_projected(&body).is_err());
    }

    fn caller() -> NativeBody {
        let mut f = MirFunc::new("caller");
        f.params = vec![ValueId(0), ValueId(1)];
        f.types = vec![MirTy::I64, MirTy::Bool, MirTy::I64, MirTy::F64, MirTy::I64, MirTy::I64, MirTy::Bool];
        f.ret_ty = Some(MirTy::I64);
        // IDs are intentionally not in field or call order. The final bool
        // is unused, but omitting it would change the wrapper's signature.
        f.blocks[0].insts = vec![
            MirInst::Call {
                target: Label(8), args: f.params.clone(), dest: ValueId(5),
                dest_hi: Some(ValueId(3)), dest_more: vec![ValueId(6)],
            },
            MirInst::Call {
                target: Label(9), args: vec![ValueId(3), ValueId(5)], dest: ValueId(2),
                dest_hi: None, dest_more: vec![],
            },
            MirInst::Bin {
                dest: ValueId(4), op: MirBinOp::Add, ty: MirTy::I64, lhs: ValueId(0), rhs: ValueId(2),
            },
        ];
        f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(4)), hi: None, more: vec![] });
        f.value_locs.insert(ValueId(4), common::DebugLoc::span(2, 10, 20));
        f.op_locs.insert(ValueId(4), common::DebugLoc::span(2, 14, 16));
        NativeBody { name: f.name.clone(), entry: Some(Label(7)), mir: f }
    }

    #[test]
    fn dependent_calls_append_all_words_and_preserve_failure_sites() {
        let body = caller();
        let (tail, sites) = prepare(&body).unwrap();
        assert_eq!(sites, [ValueId(4)]);
        assert_eq!(tail.mir.op_loc(sites[0]), common::DebugLoc::span(2, 14, 16));
        assert_eq!(tail.mir.params, [0, 1, 5, 3, 6, 2].map(ValueId));
        let (compact, compact_sites) = prepare_compact(&body).unwrap();
        assert_eq!(compact.mir.params, [ValueId(0), ValueId(2)]);
        assert_eq!(compact_sites, sites);
        assert_eq!(tail.mir.blocks[0].insts, body.mir.blocks[0].insts[2..]);
        assert_eq!(tail.entry, None);
        assert_eq!(body.mir.params.len(), 2);
        assert_eq!(body.mir.blocks[0].insts.len(), 3);
    }

    #[test]
    fn scalar_literals_stay_in_the_tail_without_becoming_parameters() {
        let mut body = caller();
        let f = &mut body.mir;
        f.types.extend([MirTy::I64, MirTy::Bool, MirTy::F64, MirTy::I64]);
        let ops = &mut f.blocks[0].insts;
        let MirInst::Call { args, .. } = &mut ops[0] else { unreachable!() };
        *args = vec![ValueId(7), ValueId(8)];
        let MirInst::Call { args, .. } = &mut ops[1] else { unreachable!() };
        args[0] = ValueId(9);
        // The first constant feeds the first call and the checked suffix.
        let MirInst::Bin { lhs, .. } = &mut ops[2] else { unreachable!() };
        *lhs = ValueId(7);
        ops.insert(0, MirInst::Const { dest: ValueId(7), c: MirConst::I64(i64::MIN) });
        ops.insert(1, MirInst::Const { dest: ValueId(8), c: MirConst::Bool(true) });
        ops.insert(3, MirInst::Const { dest: ValueId(9), c: MirConst::f64(-0.0) });
        ops.insert(5, MirInst::Const { dest: ValueId(10), c: MirConst::I64(1) });
        assert_eq!(continuation_prefix(f), &f.blocks[0].insts[..5]);
        let (tail, sites) = prepare(&body).unwrap();
        assert_eq!(sites, [ValueId(4)]);
        assert_eq!(tail.mir.params, [0, 1, 5, 3, 6, 2].map(ValueId));
        let expected = body.mir.blocks[0].insts.iter().filter(|op| !matches!(op, MirInst::Call { .. }));
        assert!(tail.mir.blocks[0].insts.iter().eq(expected));
        assert!(continuation_prefix(&tail.mir).is_empty());
        assert_eq!(prepare_compact(&body).unwrap().0.mir.params, [ValueId(2)]);
        body.mir.types[9] = MirTy::Bool;
        assert_eq!(continuation_prefix(&body.mir).len(), 3);
        assert!(package_continuation(&body).is_err());
    }

    #[test]
    fn compact_moves_scalar_work_through_last_call_but_keeps_literals_and_suffix() {
        use compiler::native_mir::{MirCmpOp, MirUnaryOp};
        let mut body = caller();
        let f = &mut body.mir;
        f.types.extend([MirTy::I64, MirTy::I64, MirTy::Bool, MirTy::I64, MirTy::I64, MirTy::I64]);
        let (first, second) = (f.blocks[0].insts[0].clone(), f.blocks[0].insts[1].clone());
        f.blocks[0].insts = vec![
            MirInst::Unary { dest: ValueId(7), op: MirUnaryOp::Neg, src: ValueId(0) },
            first,
            MirInst::Const { dest: ValueId(8), c: MirConst::I64(3) },
            MirInst::Cmp {
                dest: ValueId(9), ty: MirTy::I64, op: MirCmpOp::Eq, lhs: ValueId(7), rhs: ValueId(5),
            },
            MirInst::Select {
                dest: ValueId(10), ty: MirTy::I64, cond: ValueId(9), then: ValueId(7), els: ValueId(8),
            },
            MirInst::Bin {
                dest: ValueId(11), ty: MirTy::I64, op: MirBinOp::Mul, lhs: ValueId(5), rhs: ValueId(10),
            },
            second,
            MirInst::Bin {
                dest: ValueId(12), ty: MirTy::I64, op: MirBinOp::Xor, lhs: ValueId(11), rhs: ValueId(8),
            },
            MirInst::Bin {
                dest: ValueId(4), ty: MirTy::I64, op: MirBinOp::Add, lhs: ValueId(12), rhs: ValueId(2),
            },
        ];
        assert!(continuation_prefix(f).is_empty());
        assert_eq!(selected_prefix(f), &f.blocks[0].insts[..7]);
        assert!(prepare(&body).is_err());
        let (tail, sites) = prepare_compact(&body).unwrap();
        assert_eq!(tail.mir.params, [ValueId(11), ValueId(2)]);
        assert_eq!(sites, [ValueId(4)]);
        let original = &body.mir.blocks[0].insts;
        assert_eq!(tail.mir.blocks[0].insts, [original[2].clone(), original[7].clone(), original[8].clone()]);
        assert_eq!(tail.mir.op_loc(ValueId(4)), body.mir.op_loc(ValueId(4)));
        let selected = crate::compile_selected_bodies(&[body, tail], &[0, 1], "x86_64", true).unwrap();
        let actual = selected[0].as_ref().unwrap();
        assert_eq!(actual.inputs, Some(vec![ValueId(11), ValueId(2)]));
        assert_eq!(actual.leaf.sites, sites);
        assert_eq!(actual.leaf.code.bytes, selected[1].as_ref().unwrap().leaf.code.bytes);
    }

    #[test]
    fn compact_stops_before_other_instruction_kinds_and_rejects_invalid_prefixes() {
        use compiler::native_mir::{MirCastKind, MirUnaryOp};
        for barrier in [
            MirInst::Cast { dest: ValueId(7), kind: MirCastKind::Word, src: ValueId(0), to: MirTy::I64 },
            MirInst::Phi { dest: ValueId(7), ty: MirTy::I64, args: vec![] },
            MirInst::HostInvoke {
                native_id: 0, dest: ValueId(7), args: vec![], dest_hi: None, layout: 0,
            },
        ] {
            let mut body = caller();
            body.mir.types.push(MirTy::I64);
            body.mir.blocks[0].insts.insert(1, barrier);
            assert_eq!(selected_prefix(&body.mir).len(), 1);
            assert!(prepare_compact(&body).is_err());
        }
        let mut bad = caller();
        bad.mir.types.push(MirTy::F64);
        bad.mir.blocks[0].insts.insert(1, MirInst::Bin {
            dest: ValueId(7), ty: MirTy::F64, op: MirBinOp::Rem, lhs: ValueId(3), rhs: ValueId(3),
        });
        assert!(prepare_compact(&bad).is_err());
        bad.mir.blocks[0].insts[1] = MirInst::Unary {
            dest: ValueId(7), op: MirUnaryOp::Neg, src: ValueId(u32::MAX),
        };
        assert!(prepare_compact(&bad).is_err());
    }

    #[test]
    fn compact_keeps_branch_phi_nested_and_wide_return_inputs_in_abi_order() {
        use compiler::native_mir::{BlockId, MirBlock};
        let mut body = caller();
        let f = &mut body.mir;
        // Only v1 of the original arguments survives. The first call's
        // results v5, v3 and v6 are used by phi, return and branch only.
        f.types.push(MirTy::I64);
        f.ret_hi_ty = Some(MirTy::F64);
        f.ret_more_tys = vec![MirTy::Bool];
        let mut nested = MirBlock::new(BlockId(1));
        let mut join = MirBlock::new(BlockId(2));
        let mut add = f.blocks[0].insts.pop().unwrap();
        let MirInst::Bin { lhs, .. } = &mut add else { unreachable!() };
        *lhs = ValueId(2);
        nested.insts.push(add);
        nested.term = Some(Terminator::Jump { dest: join.id });
        f.blocks[0].term = Some(Terminator::Br { cond: ValueId(6), taken: join.id, not_taken: nested.id });
        join.insts.push(MirInst::Phi {
            dest: ValueId(7), ty: MirTy::I64, args: vec![(f.entry, ValueId(5)), (nested.id, ValueId(4))],
        });
        join.term = Some(Terminator::Return {
            lo: Some(ValueId(7)), hi: Some(ValueId(3)), more: vec![ValueId(1)],
        });
        f.blocks.extend([nested, join]);
        let (tail, sites) = prepare_compact(&crate::typed::two_slot(body)).unwrap();
        assert_eq!(tail.mir.params, [1, 5, 3, 6, 2].map(ValueId));
        assert_eq!(sites, [ValueId(4)]);
    }

    #[test]
    fn compact_checks_the_limit_after_pruning() {
        let mut body = caller();
        let f = &mut body.mir;
        f.params.extend((7..262).map(ValueId));
        f.types.resize(262, MirTy::I64);
        assert!(prepare(&body).is_err());
        assert_eq!(prepare_compact(&body).unwrap().0.mir.params, [ValueId(0), ValueId(2)]);
        let f = &mut body.mir;
        let mut lhs = ValueId(4);
        for i in 7..262 {
            let dest = ValueId(f.types.len() as u32);
            f.types.push(MirTy::I64);
            f.blocks[0].insts.push(MirInst::Bin {
                dest, op: MirBinOp::Xor, ty: MirTy::I64, lhs, rhs: ValueId(i),
            });
            lhs = dest;
        }
        f.blocks[0].term = Some(Terminator::Return { lo: Some(lhs), hi: None, more: vec![] });
        assert!(prepare_compact(&body).unwrap_err().contains("256"));
        let Some(MirInst::Bin { rhs, .. }) = body.mir.blocks[0].insts.last_mut() else { unreachable!() };
        *rhs = ValueId(0);
        assert_eq!(prepare_compact(&body).unwrap().0.mir.params.len(), 256);
    }

    #[test]
    fn mixed_batch_preserves_input_order_and_each_private_signature() {
        let original = caller();
        let full = package_continuation(&original).unwrap();
        let compact = prepare_compact(&original).unwrap().0;
        let mut no_inputs = original.clone();
        no_inputs.mir.blocks[0].insts[2] =
            MirInst::Const { dest: ValueId(4), c: MirConst::I64(42) };
        let bodies = [full, original, compact, no_inputs];
        for arch in crate::leaf_batch::TARGETS.map(|t| t.arch) {
            let reference = crate::compile_package_results(&bodies, &[0, 2], arch, true).unwrap();
            let batch = crate::compile_selected_bodies(&bodies, &[1, 0, 4, 3, 1], arch, true).unwrap();
            assert_eq!(batch.len(), 5);
            assert!(batch[2].is_err());
            let constant = batch[3].as_ref().unwrap();
            assert_eq!(constant.inputs, Some(vec![]));
            assert!(constant.leaf.sites.is_empty());
            for (i, j) in [(0, 1), (1, 0), (4, 1)] {
                let actual = batch[i].as_ref().unwrap();
                assert_eq!(actual.inputs, (j == 1).then(|| vec![ValueId(0), ValueId(2)]));
                let expected = reference[j].as_ref().unwrap();
                assert_eq!(actual.leaf.code.bytes, expected.code.bytes);
                assert_eq!(actual.leaf.sites, expected.sites);
            }
        }
    }

    #[test]
    fn batch_matches_private_body_and_keeps_refusals_in_request_order() {
        let original = caller();
        let tail = package_continuation(&original).unwrap();
        let bodies = [tail, original];
        for arch in crate::leaf_batch::TARGETS.map(|t| t.arch) {
            let expected = crate::compile_package_results(&bodies, &[0], arch, true).unwrap();
            let expected = expected[0].as_ref().unwrap();
            let batch = crate::compile_package_continuations(&bodies, &[1, 0, 2, 1], arch, true).unwrap();
            assert_eq!(batch.len(), 4);
            assert!(batch[1].is_err() && batch[2].is_err());
            for i in [0, 3] {
                let result = batch[i].as_ref().unwrap();
                assert_eq!(result.code.bytes, expected.code.bytes);
                assert_eq!(result.code.stack_bytes, expected.code.stack_bytes);
                assert_eq!(result.sites, [ValueId(4)]);
            }
        }
    }

    #[test]
    fn decline_nonprefix_calls_trivial_returns_managed_state_and_invalid_uses() {
        let reject = |change: fn(&mut MirFunc)| {
            let mut body = caller();
            change(&mut body.mir);
            assert!(package_continuation(&body).is_err());
            assert!(prepare_compact(&body).is_err());
        };
        reject(|f| {
            f.blocks[0].insts.pop();
            f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(2)), hi: None, more: vec![] });
        });
        reject(|f| {
            let MirInst::Bin { rhs, .. } = &mut f.blocks[0].insts[2] else { unreachable!() };
            *rhs = ValueId(0);
            f.blocks[0].insts.swap(1, 2);
        });
        reject(|f| f.blocks[0].insts.swap(0, 2));
        reject(|f| f.types[1] = MirTy::HeapRef);
        reject(|f| f.types[6] = MirTy::HeapRef);
        reject(|f| f.cleanup = Some(Box::new(MirFunc::new("cleanup"))));
        reject(|f| f.homes.push(MirTy::I64));
        reject(|f| f.home_base = Some(0));
        // Replacing this call with a parameter before dominance checking
        // would conceal an invalid use of the call's own result.
        reject(|f| {
            let MirInst::Call { args, .. } = &mut f.blocks[0].insts[0] else { unreachable!() };
            args[0] = ValueId(5);
        });
    }

    #[test]
    fn budget_includes_all_prefix_words_and_checked_pair_output() {
        let mut body = caller();
        body.mir.params.extend((7..257).map(ValueId));
        body.mir.types.resize(257, MirTy::I64);
        assert_eq!(package_continuation(&body).unwrap().mir.params.len(), 256);
        let mut pair = body.clone();
        let Some(Terminator::Return { hi, .. }) = &mut pair.mir.blocks[0].term else { unreachable!() };
        *hi = Some(ValueId(3));
        pair.mir.ret_hi_ty = Some(MirTy::F64);
        let mut pair = crate::typed::two_slot(pair);
        assert!(package_continuation(&pair).unwrap_err().contains("255"));
        pair.mir.params.pop();
        assert_eq!(package_continuation(&pair).unwrap().mir.params.len(), 255);
        body.mir.params.push(ValueId(257));
        body.mir.types.push(MirTy::I64);
        assert!(package_continuation(&body).unwrap_err().contains("256"));
    }
}
