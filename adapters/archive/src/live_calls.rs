//! A helper called with a live owner must return normally. This proof
//! applies to verified MIR and follows the typed encoder's checked integer
//! semantics. Even a pure callee can panic on overflow.
use compiler::native_mir::{MirFunc, MirInst as Inst, MirTy as Ty, MirUnaryOp as Unary, Terminator};
use std::collections::HashMap;

pub(crate) fn scalar(ty: Ty) -> bool {
    matches!(ty, Ty::I64 | Ty::Bool | Ty::F64)
}

pub(crate) fn safe_inst(f: &MirFunc, inst: &Inst) -> bool {
    match inst {
        Inst::HostInvoke { .. } => matches!(super::numeric::decode(f, inst), Ok(Some(_))),
        Inst::Const { dest, c } => f.ty(*dest) == c.ty() && scalar(c.ty()),
        Inst::Bin { dest, ty, op, lhs, rhs } => {
            super::inline_binary(*ty, *op).is_some()
                && f.ty(*dest) == *ty && f.ty(*lhs) == *ty && f.ty(*rhs) == *ty
        }
        Inst::Cmp { dest, ty, op, lhs, rhs } => {
            super::compare(*ty, *op).is_ok()
                && f.ty(*dest) == Ty::Bool && f.ty(*lhs) == *ty && f.ty(*rhs) == *ty
        }
        Inst::Cast { dest, kind, src, to } => {
            f.ty(*dest) == *to && super::inline_cast(*kind, f.ty(*src), *to).is_some()
        }
        Inst::Unary { dest, op: Unary::Neg, src } => {
            f.ty(*dest) == Ty::F64 && f.ty(*src) == Ty::F64
        }
        Inst::Unary { dest, op: Unary::Not, src } => {
            f.ty(*dest) == Ty::Bool && matches!(f.ty(*src), Ty::Bool | Ty::I64)
        }
        Inst::Select { dest, ty, cond, then, els } => {
            scalar(*ty) && f.ty(*dest) == *ty && f.ty(*cond) == Ty::Bool
                && f.ty(*then) == *ty && f.ty(*els) == *ty
        }
        Inst::Phi { dest, ty, args } => {
            scalar(*ty) && f.ty(*dest) == *ty && !args.is_empty()
                && args.iter().all(|&(_, v)| f.ty(v) == *ty)
        }
        _ => false,
    }
}

pub(crate) fn safe(f: &MirFunc) -> bool {
    safe_body(f, false, false, |_| false)
}

// Only discharge direct calls after validating every signature and ruling
// out recursion. Otherwise keep the postorder for checked guard construction.
pub(super) fn checked_order(
    root: u32, bodies: &[super::NativeBody], labels: &HashMap<u32, super::Callee>,
) -> Result<Option<Vec<u32>>, String> {
    let order = super::live_graph::order(root, bodies, labels)?;
    // The caller already tried the leaf case.
    if order.len() > 1 && order.iter().all(|label| {
        safe_body(&bodies[labels[label].index as usize].mir, false, false, |op| matches!(op, Inst::Call { .. }))
    }) {
        return Ok(None);
    }
    Ok(Some(order))
}

// The individual functions have already passed safe_body. Check every
// selected component, including unreachable calls and disconnected cycles.
// Count incoming edges, then peel callers in order without storing edges.
pub(super) fn check_group(
    bodies: &[&super::NativeBody], labels: &HashMap<u32, super::Callee>,
) -> Result<(), String> {
    let mut incoming = vec![0usize; bodies.len()];
    for body in bodies {
        let f = &body.mir;
        for inst in f.blocks.iter().flat_map(|b| &b.insts) {
            let Inst::Call { dest, dest_hi, dest_more, target, args } = inst else { continue };
            let callee = labels.get(&target.0)
                .ok_or_else(|| format!("{}: missing call target {}", body.name, target.0))?;
            let index = callee.index as usize;
            let g = &bodies[index].mir;
            // Check the source signatures, before any hidden buffer argument
            // or result bitcasts are introduced by the private package ABI.
            let mismatch = |detail: std::fmt::Arguments<'_>| {
                format!("{}: call signature mismatch at {dest} for {}: {detail}", body.name, bodies[index].name)
            };
            if args.len() != g.params.len() {
                return Err(mismatch(format_args!("expected {} arguments, got {}", g.params.len(), args.len())));
            }
            for (i, (&a, &p)) in args.iter().zip(&g.params).enumerate() {
                if f.ty(a) != g.ty(p) {
                    return Err(mismatch(format_args!("argument {} expected {}, got {}", i + 1, g.ty(p), f.ty(a))));
                }
            }
            if dest_hi.is_some() != g.ret_hi_ty.is_some() || dest_more.len() != g.ret_more_tys.len() {
                let expected = 1 + usize::from(g.ret_hi_ty.is_some()) + g.ret_more_tys.len();
                let actual = 1 + usize::from(dest_hi.is_some()) + dest_more.len();
                return Err(mismatch(format_args!("expected {expected} result words, got {actual}")));
            }
            let outputs = std::iter::once(dest).chain(dest_hi).chain(dest_more);
            let results = g.ret_ty.iter().chain(&g.ret_hi_ty).chain(&g.ret_more_tys);
            for (i, (&v, &ty)) in outputs.zip(results).enumerate() {
                if f.ty(v) != ty {
                    return Err(mismatch(format_args!("result {} expected {ty}, got {}", i + 1, f.ty(v))));
                }
            }
            incoming[index] += 1;
        }
    }
    let mut ready: Vec<_> = (0..bodies.len()).filter(|&i| incoming[i] == 0).collect();
    let mut remaining = bodies.len();
    while let Some(i) = ready.pop() {
        remaining -= 1;
        for inst in bodies[i].mir.blocks.iter().flat_map(|b| &b.insts) {
            if let Inst::Call { target, .. } = inst {
                let j = labels[&target.0].index as usize;
                incoming[j] -= 1;
                if incoming[j] == 0 { ready.push(j); }
            }
        }
    }
    if remaining != 0 { return Err("recursive package group".into()); }
    Ok(())
}

pub(crate) fn safe_body(
    f: &MirFunc, allow_loops: bool, allow_multiple: bool, mut extra: impl FnMut(&Inst) -> bool,
) -> bool {
    if f.entry.index() != 0 || f.blocks.is_empty()
        || !f.ret_ty.is_some_and(scalar) || (!f.ret_more_tys.is_empty() && (!allow_multiple || f.ret_hi_ty.is_none()
            || !f.ret_more_tys.iter().copied().all(scalar)))
        || f.ret_hi_ty.is_some_and(|ty| !allow_multiple || !scalar(ty))
        || f.params.iter().any(|&v| !scalar(f.ty(v)))
        || f.cleanup.is_some() || !f.homes.is_empty() || f.home_base.is_some()
        || f.opaque_words || f.wait_owners.is_some() || f.emit_refusal.is_some()
    {
        return false;
    }
    // Live-owner proofs require strictly increasing targets. Only package
    // callers that have ruled out poll obligations may allow backedges.
    // Entry receives ABI arguments and cannot be an internal destination.
    for (i, b) in f.blocks.iter().enumerate() {
        if b.id.index() != i || !b.insts.iter().all(|op| {
            safe_inst(f, op) || extra(op)
        }) {
            return false;
        }
        let target = |j: usize| j != 0 && j < f.blocks.len() && (allow_loops || i < j);
        match &b.term {
            Some(Terminator::Return { lo: Some(v), hi, more })
                if Some(f.ty(*v)) == f.ret_ty && hi.map(|h| f.ty(h)) == f.ret_hi_ty
                    && more.len() == f.ret_more_tys.len()
                    && more.iter().zip(&f.ret_more_tys).all(|(&v, &ty)| f.ty(v) == ty) => {}
            Some(Terminator::Jump { dest }) if target(dest.index()) => {}
            Some(Terminator::Br { cond, taken, not_taken })
                if f.ty(*cond) == Ty::Bool && target(taken.index()) && target(not_taken.index()) => {}
            _ => return false,
        }
    }
    true
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{BlockId, Label, MirBinOp as Bin, MirBlock, MirConst, ValueId};

    fn flip() -> MirFunc {
        let mut f = MirFunc::new("flip");
        f.params = vec![ValueId(0)];
        f.types = vec![Ty::I64; 3];
        f.ret_ty = Some(Ty::I64);
        f.blocks[0].insts = vec![
            Inst::Const { dest: ValueId(1), c: MirConst::I64(1) },
            Inst::Bin {
                dest: ValueId(2), op: Bin::Xor, ty: Ty::I64, lhs: ValueId(0), rhs: ValueId(1),
            },
        ];
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        f
    }

    #[cfg(feature = "leaves")]
    #[test]
    fn group_checks_every_result_word_even_if_the_caller_ignores_it() {
        use super::super::{Callee, NativeBody};
        let check = |count: usize, received: usize, wrong: Option<usize>| {
            let mut g = MirFunc::new("fields");
            g.types = vec![Ty::I64, Ty::Bool, Ty::F64];
            g.params = vec![ValueId(0), ValueId(1), ValueId(2)];
            let fields: Vec<_> = g.params.iter().copied().cycle().take(count).collect();
            g.ret_ty = Some(g.ty(fields[0]));
            g.ret_hi_ty = fields.get(1).map(|&v| g.ty(v));
            g.ret_more_tys = fields.iter().skip(2).map(|&v| g.ty(v)).collect();
            g.blocks[0].term = Some(Terminator::Return {
                lo: Some(fields[0]), hi: fields.get(1).copied(), more: fields.into_iter().skip(2).collect(),
            });
            let mut f = MirFunc::new("caller");
            f.params = g.params.clone();
            f.types = g.types.clone();
            let mut outputs = Vec::new();
            for (i, &ty) in g.types.iter().cycle().take(received).enumerate() {
                outputs.push(ValueId(f.types.len() as u32));
                f.types.push(if wrong == Some(i) { g.types[(i + 1) % 3] } else { ty });
            }
            f.blocks[0].insts.push(Inst::Call {
                dest: outputs[0], dest_hi: outputs.get(1).copied(), dest_more: outputs.into_iter().skip(2).collect(),
                target: Label(8), args: f.params.clone(),
            });
            f.ret_ty = Some(Ty::I64);
            f.blocks[0].term = Some(Terminator::Return { lo: Some(ValueId(0)), hi: None, more: vec![] });
            f.verify().unwrap();
            let labels = HashMap::from([(8, Callee {
                index: 1, result: Ty::I64, high: g.ret_hi_ty, option_tag: false,
            })]);
            let caller = NativeBody { name: f.name.clone(), entry: None, mir: f };
            let fields = NativeBody { name: g.name.clone(), entry: Some(Label(8)), mir: g };
            let fields = if count > 1 { super::super::two_slot(fields) } else { fields };
            fields.mir.verify().unwrap();
            check_group(&[&caller, &fields], &labels)
        };
        for n in [2, 3, 16] {
            check(n, n, None).unwrap();
            for i in 0..n {
                let err = check(n, n, Some(i)).unwrap_err();
                assert!(err.contains(&format!("result {} expected", i + 1)), "{err}");
            }
            for (expected, actual) in [(n, n - 1), (n - 1, n)] {
                let err = check(expected, actual, None).unwrap_err();
                assert!(err.contains("result words"), "{err}");
            }
        }
    }

    #[test]
    fn bitwise_leaf_but_no_checked_arithmetic() {
        let mut f = flip();
        f.verify().unwrap();
        assert!(safe(&f));
        for op in [Bin::Add, Bin::Sub, Bin::Mul, Bin::Div, Bin::Rem, Bin::Pow, Bin::Shl, Bin::Shr] {
            f.blocks[0].insts[1] = Inst::Bin {
                dest: ValueId(2), op, ty: Ty::I64, lhs: ValueId(0), rhs: ValueId(1),
            };
            assert!(!safe(&f), "{op:?}");
        }
        f.blocks[0].insts[1] = Inst::Unary { dest: ValueId(2), op: Unary::Neg, src: ValueId(0) };
        assert!(!safe(&f));
    }

    #[test]
    fn reject_calls_memory_panic_and_cleanup_even_if_unused() {
        let mut f = flip();
        let dest = ValueId(3);
        f.types.push(Ty::I64);
        for op in [
            Inst::Call { dest, target: Label(3), args: vec![ValueId(0)], dest_hi: None, dest_more: vec![] },
            Inst::CallIndirect { dest, callee: ValueId(0), args: vec![], pair: None, dicts: 0 },
            Inst::Index { dest, array: ValueId(0), index: ValueId(1), unchecked: true },
            Inst::Panic { dest, msg: ValueId(0), explicit: true },
        ] {
            f.blocks[0].insts.push(op);
            assert!(!safe(&f));
            f.blocks[0].insts.pop();
        }
        f.cleanup = Some(Box::new(MirFunc::new("cleanup")));
        assert!(!safe(&f));
        f.cleanup = None;
        f.params.push(dest);
        f.types[3] = Ty::HeapRef;
        assert!(!safe(&f));
    }

    #[test]
    fn every_branch_must_move_forward_to_a_normal_return() {
        let mut f = flip();
        f.types.push(Ty::Bool);
        f.params.push(ValueId(3));
        let mut left = MirBlock::new(BlockId(1));
        left.term = f.blocks[0].term.take();
        let mut right = left.clone();
        right.id = BlockId(2);
        f.blocks[0].term = Some(Terminator::Br {
            cond: ValueId(3), taken: left.id, not_taken: right.id,
        });
        f.blocks.extend([left, right]);
        f.verify().unwrap();
        assert!(safe(&f));
        for dest in [0, 2, 3] {
            f.blocks[2].term = Some(Terminator::Jump { dest: BlockId(dest) });
            assert!(!safe(&f));
        }
        f.blocks[2].term = Some(Terminator::Unreachable);
        assert!(!safe(&f));
        f.blocks[2].term = None;
        assert!(!safe(&f));
    }
}

#[cfg(test)]
#[path = "live_float_tests.rs"]
mod float_tests;
