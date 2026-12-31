//! The leaf proof must only accept floating operations whose typed lowering
//! cannot report a checked failure or invoke an external function.
use super::safe;
use compiler::native_mir::{
    MirBinOp as Bin, MirCastKind as Cast, MirCmpOp as Cmp, MirFunc, MirInst as Inst,
    MirTy as Ty, MirUnaryOp as Unary, Terminator, ValueId,
};
use Ty::{Bool, F64, I64};

fn leaf(params: &[Ty], result: Ty, inst: Inst) -> MirFunc {
    let mut f = MirFunc::new("float_leaf");
    f.params = (0..params.len() as u32).map(ValueId).collect();
    f.types.extend_from_slice(params);
    f.types.push(result);
    f.ret_ty = Some(result);
    f.blocks[0].term = Some(Terminator::Return {
        lo: Some(inst.dest()), hi: None, more: vec![],
    });
    f.blocks[0].insts.push(inst);
    f
}

// Keep the outer signature consistent when corrupting an operand or
// destination so rejection cannot be attributed to a bad return shape.
fn accepts_exact_shape(f: MirFunc) {
    f.verify().unwrap();
    assert!(safe(&f), "{:?}", f.blocks[0].insts);
    for i in 0..f.types.len() {
        let mut bad = f.clone();
        bad.types[i] = if f.types[i] == F64 { I64 } else { F64 };
        if i == f.params.len() {
            bad.ret_ty = Some(bad.types[i]);
        }
        assert!(!safe(&bad), "unexpected type at v{i} in {:?}", f.blocks[0].insts);
    }
}

#[test]
fn float_arithmetic_is_total_but_checked_integer_ops_and_libm_are_excluded() {
    for op in [Bin::Add, Bin::Sub, Bin::Mul, Bin::Div, Bin::Rem, Bin::Pow, Bin::BitAnd, Bin::Shl] {
        let binary = |ty| Inst::Bin {
            dest: ValueId(2), op, ty, lhs: ValueId(0), rhs: ValueId(1),
        };
        let f = leaf(&[F64, F64], F64, binary(F64));
        if matches!(op, Bin::Add | Bin::Sub | Bin::Mul | Bin::Div) {
            accepts_exact_shape(f);
            assert!(!safe(&leaf(&[F64, F64], F64, binary(I64))));
            assert!(!safe(&leaf(&[I64, I64], I64, binary(I64))));
        } else {
            assert!(!safe(&f), "{op:?}");
        }
    }
    let neg = Inst::Unary { dest: ValueId(1), op: Unary::Neg, src: ValueId(0) };
    accepts_exact_shape(leaf(&[F64], F64, neg.clone()));
    assert!(!safe(&leaf(&[I64], I64, neg)));
    let not = Inst::Unary { dest: ValueId(1), op: Unary::Not, src: ValueId(0) };
    assert!(!safe(&leaf(&[F64], Bool, not)));
}

#[test]
fn float_comparisons_require_two_doubles_and_a_boolean_result() {
    for op in [Cmp::Lt, Cmp::Le, Cmp::Gt, Cmp::Ge, Cmp::Eq, Cmp::Ne,
               Cmp::ULt, Cmp::ULe, Cmp::UGt, Cmp::UGe] {
        let cmp = |ty| Inst::Cmp {
            dest: ValueId(2), op, ty, lhs: ValueId(0), rhs: ValueId(1),
        };
        let f = leaf(&[F64, F64], Bool, cmp(F64));
        if matches!(op, Cmp::ULt | Cmp::ULe | Cmp::UGt | Cmp::UGe) {
            assert!(!safe(&f), "{op:?}");
        } else {
            accepts_exact_shape(f);
            assert!(!safe(&leaf(&[F64, F64], Bool, cmp(I64))));
        }
    }
}

#[test]
fn scalar_casts_require_supported_direction_and_matching_destination() {
    let types = [I64, F64, Bool, Ty::MaybeObj];
    for kind in [Cast::RoundF32, Cast::Word, Cast::FloatToInt, Cast::IntToFloat] {
        for src in types {
            for to in types {
                let cast = Inst::Cast { dest: ValueId(1), kind, src: ValueId(0), to };
                let allowed = matches!((kind, src, to),
                    (Cast::RoundF32, F64, F64) | (Cast::Word, Bool | F64, I64)
                    | (Cast::Word, I64, F64) | (Cast::FloatToInt, F64, I64)
                    | (Cast::IntToFloat, I64, F64));
                for dest in types {
                    let f = leaf(&[src], dest, cast.clone());
                    let expected = allowed && dest == to;
                    if expected { f.verify().unwrap(); }
                    assert_eq!(safe(&f), expected, "{kind:?} {src:?} -> {to:?}, dest {dest:?}");
                }
            }
        }
    }
}
