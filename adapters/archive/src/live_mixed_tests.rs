//! A helper may compute a floating-point result after a checked sum. Only
//! the sum belongs in the owner's failure predicate.
use super::{guard, sequence_tests::fails, template};
use compiler::native_mir::{
    BlockId, MirBinOp as Bin, MirBlock, MirCastKind as Cast, MirCmpOp as Cmp, MirConst,
    MirFunc, MirInst as Inst, MirTy as Ty, MirUnaryOp as Unary, Terminator, ValueId,
};
use std::collections::HashMap;
use Ty::{Bool, F64, I64};

fn ret(id: u32) -> Terminator {
    Terminator::Return { lo: Some(ValueId(id)), hi: None, more: vec![] }
}

fn binary(id: u32, op: Bin, ty: Ty, left: u32, right: u32) -> Inst {
    Inst::Bin { dest: ValueId(id), op, ty, lhs: ValueId(left), rhs: ValueId(right) }
}

fn cast(id: u32, kind: Cast, src: u32, to: Ty) -> Inst {
    Inst::Cast { dest: ValueId(id), kind, src: ValueId(src), to }
}

fn host(id: u32, native_id: u16, arg: u32) -> Inst {
    Inst::HostInvoke {
        dest: ValueId(id), native_id, args: vec![ValueId(arg)], dest_hi: None, layout: 0,
    }
}

fn index() -> MirFunc {
    let mut f = MirFunc::new("mixed_index");
    f.params = vec![ValueId(0), ValueId(1)];
    f.types = vec![I64, I64, I64, F64, F64, F64, F64, F64, I64];
    f.ret_ty = Some(I64);
    f.blocks[0].insts = vec![
        binary(2, Bin::Add, I64, 0, 1),
        cast(3, Cast::IntToFloat, 2, F64),
        Inst::Const { dest: ValueId(4), c: MirConst::F64(2.0_f64.to_bits()) },
        binary(5, Bin::Div, F64, 3, 4),
        Inst::Unary { dest: ValueId(6), op: Unary::Neg, src: ValueId(5) },
        cast(7, Cast::RoundF32, 6, F64),
        cast(8, Cast::FloatToInt, 7, I64),
    ];
    f.blocks[0].term = Some(ret(8));
    f
}

fn only_sum(f: &MirFunc) {
    f.verify().unwrap();
    let g = guard(f).expect("a total float tail must leave the checked sum guard intact");
    assert_eq!(g.site, 2);
    for (x, y) in [(0, 0), (i64::MAX, 1), (i64::MIN, -1), (i64::MIN, i64::MAX), (7, -4)] {
        // The evaluator also rejects any replayed float wire instructions.
        assert_eq!(fails(&g, x, y), x.checked_add(y).is_none(), "{x} + {y}");
    }
}

fn rejected(f: &MirFunc) {
    f.verify().unwrap();
    assert!(template(f, &HashMap::new(), &mut Some(0), false).is_none());
}

#[test]
fn checked_sum_can_feed_total_float_operations_in_the_return_path() {
    for op in [Bin::Add, Bin::Sub, Bin::Mul, Bin::Div] {
        let mut f = index();
        f.blocks[0].insts[3] = binary(5, op, F64, 3, 4);
        only_sum(&f);
    }
    let mut f = index();
    f.blocks[0].insts[1] = cast(3, Cast::Word, 2, F64);
    f.blocks[0].insts[6] = cast(8, Cast::Word, 7, I64);
    only_sum(&f);
    f.blocks[0].insts[1] = host(3, common::FFI_F32_FROM_BITS_ID, 2);
    f.blocks[0].insts[5] = host(7, common::NUM_SQRT_ID, 6);
    f.blocks[0].insts[6] = host(8, common::FFI_F32_BITS_ID, 7);
    only_sum(&f);
}

#[test]
fn unchecked_float_tail_does_not_license_unsupported_math() {
    for op in [Bin::Pow, Bin::Rem] {
        let mut f = index();
        f.blocks[0].insts[3] = binary(5, op, F64, 3, 4);
        rejected(&f);
    }
}

#[test]
fn float_derived_checked_operands_are_rejected_even_after_raw_integer_operations() {
    for source in [
        cast(8, Cast::FloatToInt, 7, I64),
        cast(8, Cast::Word, 7, I64),
        host(8, common::FFI_F32_BITS_ID, 7),
    ] {
        let mut f = index();
        f.blocks[0].insts[6] = source;
        f.types.extend([I64, I64, I64]);
        f.blocks[0].insts.extend([
            binary(9, Bin::Xor, I64, 8, 1),
            host(10, common::NUM_WRAPPING_NEG_ID, 9),
            binary(11, Bin::Sub, I64, 0, 10),
        ]);
        f.blocks[0].term = Some(ret(11));
        rejected(&f);
        f.blocks[0].insts.truncate(7);
        f.types.truncate(10);
        f.blocks[0].insts.push(binary(9, Bin::Add, I64, 8, 0));
        f.blocks[0].term = Some(ret(9));
        rejected(&f);
    }
}

#[test]
fn floating_comparisons_and_derived_integer_flags_cannot_control_a_check() {
    for (ty, lhs, rhs) in [(F64, 7, 4), (I64, 9, 0)] {
        let mut f = index();
        f.types.extend([I64, Bool, I64]);
        f.blocks[0].insts.push(binary(9, Bin::BitAnd, I64, 8, 1));
        f.blocks[0].insts.push(Inst::Cmp {
            dest: ValueId(10), op: Cmp::Lt, ty, lhs: ValueId(lhs), rhs: ValueId(rhs),
        });
        f.blocks[0].term = Some(Terminator::Br {
            cond: ValueId(10), taken: BlockId(1), not_taken: BlockId(2),
        });
        let mut checked = MirBlock::new(BlockId(1));
        checked.insts.push(binary(11, Bin::Sub, I64, 0, 1));
        checked.term = Some(ret(11));
        let mut other = MirBlock::new(BlockId(2));
        other.term = Some(ret(0));
        f.blocks.extend([checked, other]);
        rejected(&f);
    }
}

// Return (if bits_as_float(x) < bits_as_float(y) { x } else { y }) ^ (x + y).
// The floating decision matters to the result but not to the checked sum.
fn float_diamond() -> MirFunc {
    let mut f = MirFunc::new("float_diamond");
    f.params = vec![ValueId(0), ValueId(1)];
    f.types = vec![I64, I64, F64, F64, Bool, I64, I64, I64];
    f.ret_ty = Some(I64);
    f.blocks.extend((1..4).map(|id| MirBlock::new(BlockId(id))));
    f.blocks[0].insts = vec![
        cast(2, Cast::Word, 0, F64),
        cast(3, Cast::Word, 1, F64),
        Inst::Cmp { dest: ValueId(4), op: Cmp::Lt, ty: F64, lhs: ValueId(2), rhs: ValueId(3) },
    ];
    f.blocks[0].term = Some(Terminator::Br {
        cond: ValueId(4), taken: BlockId(1), not_taken: BlockId(2),
    });
    for id in [1, 2] {
        f.blocks[id].term = Some(Terminator::Jump { dest: BlockId(3) });
    }
    f.blocks[3].insts = vec![
        Inst::Phi {
            dest: ValueId(5), ty: I64,
            args: vec![(BlockId(1), ValueId(0)), (BlockId(2), ValueId(1))],
        },
        binary(6, Bin::Add, I64, 0, 1),
        binary(7, Bin::Xor, I64, 5, 6),
    ];
    f.blocks[3].term = Some(ret(7));
    f
}

#[test]
fn float_join_recovers_reachability_but_not_the_selected_value() {
    let mut f = float_diamond();
    f.verify().unwrap();
    let g = guard(&f).unwrap();
    assert_eq!(g.site, 6);
    for (x, y) in [(1, 2), (2, 1), (i64::MAX, 1), (i64::MIN, -1), (i64::MIN, i64::MAX)] {
        assert_eq!(fails(&g, x, y), x.checked_add(y).is_none());
    }

    f.blocks[3].insts[1] = binary(6, Bin::Add, I64, 5, 1);
    rejected(&f);
}

#[test]
fn partial_joins_inside_a_float_branch_keep_the_outer_path_open() {
    let mut f = float_diamond();
    // Split one arm again and rejoin it at bb6 before the outer join.
    f.blocks.extend((4..7).map(|id| MirBlock::new(BlockId(id))));
    f.blocks[1].term = Some(Terminator::Br {
        cond: ValueId(4), taken: BlockId(4), not_taken: BlockId(5),
    });
    for id in [4, 5] {
        f.blocks[id].term = Some(Terminator::Jump { dest: BlockId(6) });
    }
    f.blocks[6].term = Some(Terminator::Jump { dest: BlockId(3) });
    let Inst::Phi { args, .. } = &mut f.blocks[3].insts[0] else { unreachable!() };
    args[0].0 = BlockId(6);
    f.verify().unwrap();
    let g = guard(&f).unwrap();
    assert!(fails(&g, i64::MAX, 1));
    assert!(!fails(&g, 1, 1));

    // A check at the inner join still depends on the first comparison.
    let sum = f.blocks[3].insts.remove(1);
    f.blocks[6].insts.push(sum);
    f.blocks[3].insts.pop();
    f.blocks[3].term = Some(ret(5));
    rejected(&f);
}

#[test]
fn a_join_with_a_bypass_is_still_float_dependent() {
    let mut f = float_diamond();
    // Both arms still have edges to the join, but one can return early.
    f.blocks[1].insts.push(Inst::Cmp {
        dest: ValueId(8), op: Cmp::Lt, ty: I64, lhs: ValueId(0), rhs: ValueId(1),
    });
    f.types.push(Bool);
    f.blocks[1].term = Some(Terminator::Br {
        cond: ValueId(8), taken: BlockId(4), not_taken: BlockId(3),
    });
    let mut early = MirBlock::new(BlockId(4));
    early.term = Some(ret(1));
    f.blocks.push(early);
    rejected(&f);
}

#[test]
fn float_join_restores_the_enclosing_integer_branch_mask() {
    let mut f = float_diamond();
    // Enter the entire diamond only if x < y. Its join must restore that
    // predicate, not unconditional reachability.
    let mut split = MirBlock::new(BlockId(4));
    split.insts = std::mem::take(&mut f.blocks[0].insts);
    split.term = f.blocks[0].term.take();
    let mut early = MirBlock::new(BlockId(5));
    early.term = Some(ret(0));
    f.blocks.extend([split, early]);
    f.types.push(Bool);
    f.blocks[0].insts.push(Inst::Cmp {
        dest: ValueId(8), op: Cmp::Lt, ty: I64, lhs: ValueId(0), rhs: ValueId(1),
    });
    f.blocks[0].term = Some(Terminator::Br {
        cond: ValueId(8), taken: BlockId(4), not_taken: BlockId(5),
    });
    f.verify().unwrap();
    let g = guard(&f).unwrap();
    for (x, y) in [(1, i64::MAX), (i64::MAX, 1), (-1, i64::MIN), (i64::MIN, -1), (1, 2)] {
        assert_eq!(fails(&g, x, y), x < y && x.checked_add(y).is_none());
    }
}

#[test]
fn recheck_dependencies_after_substituting_nested_arguments_and_results() {
    use compiler::native_mir::Label;
    let mut child = index();
    // The checked sum consumes two integer arguments. Its result is
    // converted to float and back, so the return cannot feed a guard.
    let plan = template(&child, &HashMap::new(), &mut Some(0), true).unwrap();
    let children = HashMap::from([(7, plan)]);
    let call = |arg| Inst::Call {
        dest: ValueId(9), target: Label(7), args: vec![ValueId(arg), ValueId(1)],
        dest_hi: None, dest_more: vec![],
    };
    let mut f = index();
    f.types.push(I64);
    f.blocks[0].insts.push(call(0));
    f.blocks[0].term = Some(ret(9));
    f.verify().unwrap();
    let outer = template(&f, &children, &mut Some(100), false).unwrap();
    let g = super::finish(&f, outer).unwrap();
    assert!(fails(&g, i64::MAX, 1));
    assert!(!fails(&g, 1, -1));

    // The child result is unused, but its sum can still panic.
    f.blocks[0].term = Some(ret(0));
    f.blocks[0].insts[7] = call(8);
    f.verify().unwrap();
    assert!(template(&f, &children, &mut Some(100), false).is_none());

    f.blocks[0].insts[7] = call(0);
    f.types.push(I64);
    f.blocks[0].insts.push(binary(10, Bin::Mul, I64, 9, 1));
    f.verify().unwrap();
    assert!(template(&f, &children, &mut Some(100), false).is_none());

    // A total child can accept the derived integer. An unrelated checked
    // operation must still use the original values after substitution.
    child.blocks[0].insts[0] = binary(2, Bin::Xor, I64, 0, 1);
    child.verify().unwrap();
    let plan = template(&child, &HashMap::new(), &mut Some(0), true).unwrap();
    let children = HashMap::from([(7, plan)]);
    f.blocks[0].insts[7] = call(8);
    f.blocks[0].insts[8] = binary(10, Bin::Mul, I64, 0, 1);
    f.verify().unwrap();
    let outer = template(&f, &children, &mut Some(100), false).unwrap();
    let g = super::finish(&f, outer).unwrap();
    assert!(fails(&g, i64::MAX / 2, 3));
    assert!(!fails(&g, 2, 3));
}
