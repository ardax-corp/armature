//! Predict a leaf's single checked operation before entering it with a live
//! owner. Only raw, nontrapping typed records may appear in the predicate.
use compiler::native_mir::{
    MirBinOp as Bin, MirConst, MirFunc, MirInst as Inst, MirTy as Ty, MirUnaryOp, Terminator, ValueId,
};

#[derive(Clone, Copy)]
enum Input {
    Param(usize),
    Literal(i64),
}

#[derive(Clone, Copy)]
enum Check {
    Add, Sub, Mul, Shift, Div, Rem,
}

#[derive(Clone, Copy)]
pub(super) struct Guard {
    pub site: i64,
    check: Check,
    left: Input,
    right: Input,
}

/// The enclosing group has verified SSA and call signatures. Resolve
/// operands by parameter position, not by the callee's local numbering.
pub(super) fn guard(f: &MirFunc) -> Option<Guard> {
    let [b] = f.blocks.as_slice() else { return None };
    if f.entry.index() != 0 || b.id != f.entry || f.ret_ty != Some(Ty::I64)
        || f.ret_hi_ty.is_some() || !f.ret_more_tys.is_empty()
        || f.params.iter().any(|&v| !matches!(f.ty(v), Ty::I64 | Ty::Bool | Ty::F64))
        || f.cleanup.is_some() || !f.homes.is_empty() || f.home_base.is_some()
        || f.opaque_words || f.wait_owners.is_some() || f.emit_refusal.is_some()
    {
        return None;
    }
    let Some(Terminator::Return { lo: Some(result), hi: None, more }) = &b.term else { return None };
    let (op, prefix) = b.insts.split_last()?;
    if !more.is_empty() || *result != op.dest() || f.ty(*result) != Ty::I64
        || !prefix.iter().all(|inst| matches!(inst,
            Inst::Const { dest, c: MirConst::I64(_) } if f.ty(*dest) == Ty::I64))
    {
        return None;
    }
    let input = |id: ValueId| {
        if f.ty(id) != Ty::I64 { return None; }
        if let Some(pos) = f.params.iter().position(|&v| v == id) {
            return Some(Input::Param(pos));
        }
        prefix.iter().find_map(|inst| match inst {
            Inst::Const { dest, c: MirConst::I64(n) } if *dest == id => Some(Input::Literal(*n)),
            _ => None,
        })
    };
    let (check, left, right) = match op {
        Inst::Bin { op, ty: Ty::I64, lhs, rhs, .. } => {
            let check = match op {
                Bin::Add => Check::Add,
                Bin::Sub => Check::Sub,
                Bin::Mul => Check::Mul,
                Bin::Shl | Bin::Shr => Check::Shift,
                Bin::Div => Check::Div,
                Bin::Rem => Check::Rem,
                _ => return None,
            };
            (check, input(*lhs)?, input(*rhs)?)
        }
        Inst::Unary { op: MirUnaryOp::Neg, src, .. } =>
            (Check::Sub, Input::Literal(0), input(*src)?),
        _ => return None,
    };
    Some(Guard { site: i64::from(result.0), check, left, right })
}

// Wire tags from adapters/typed.h. A comparison yields an I32 suitable
// for a branch. Bitwise operations also combine two such comparisons.
const CONST: i64 = 1;
const I64: i64 = 3;
const ADD: i64 = 20;
const SUB: i64 = 21;
const MUL: i64 = 22;
const EQ: i64 = 23;
const SLT: i64 = 24;
const AND: i64 = 25;
const OR: i64 = 26;
const XOR: i64 = 27;
const NE: i64 = 28;
const UGE: i64 = 35;
const ASHR: i64 = 37;
const SMUL_HIGH: i64 = 45;

impl Guard {
    /// Append a predicate that is true on failure, without executing the
    /// potentially trapping operation or reading the callee's frame.
    pub fn emit(&self, out: &mut Vec<i64>, next: &mut i64, args: &[i64]) -> i64 {
        let mut emit = |tag, a, b| {
            let id = *next;
            out.extend([tag, a, b]);
            *next += 1;
            id
        };
        let read = |v, emit: &mut dyn FnMut(i64, i64, i64) -> i64| match v {
            Input::Param(i) => args[i],
            Input::Literal(n) => emit(CONST, I64, n),
        };
        // A constant offset needs just one comparison. Use a wider delta
        // so subtracting MIN is representable during compilation.
        let offset = match (self.check, self.left, self.right) {
            (Check::Add, Input::Param(i), Input::Literal(n))
            | (Check::Add, Input::Literal(n), Input::Param(i)) => Some((i, i128::from(n))),
            (Check::Sub, Input::Param(i), Input::Literal(n)) => Some((i, -i128::from(n))),
            _ => None,
        };
        if let Some((i, delta)) = offset {
            if delta >= 0 {
                let max = emit(CONST, I64, (i128::from(i64::MAX) - delta) as i64);
                return emit(SLT, max, args[i]);
            }
            let min = emit(CONST, I64, (i128::from(i64::MIN) - delta) as i64);
            return emit(SLT, args[i], min);
        }
        let y = read(self.right, &mut emit);
        match self.check {
            Check::Shift => {
                let width = emit(CONST, I64, 64);
                emit(UGE, y, width)
            }
            Check::Rem => {
                // MIN % -1 is defined as zero in Coil.
                let zero = emit(CONST, I64, 0);
                emit(EQ, y, zero)
            }
            Check::Div => {
                let x = read(self.left, &mut emit);
                let zero = emit(CONST, I64, 0);
                let empty = emit(EQ, y, zero);
                let min = emit(CONST, I64, i64::MIN);
                let neg = emit(CONST, I64, -1);
                let low = emit(EQ, x, min);
                let minus_one = emit(EQ, y, neg);
                let overflow = emit(AND, low, minus_one);
                emit(OR, empty, overflow)
            }
            Check::Mul => {
                // The full signed product fits iff the upper half is the
                // sign extension of the wrapping lower half.
                let x = read(self.left, &mut emit);
                let value = emit(MUL, x, y);
                let bits = emit(CONST, I64, 63);
                let sign = emit(ASHR, value, bits);
                let high = emit(SMUL_HIGH, x, y);
                emit(NE, high, sign)
            }
            Check::Sub if matches!(self.left, Input::Literal(0)) => {
                let min = emit(CONST, I64, i64::MIN);
                emit(EQ, y, min)
            }
            Check::Add | Check::Sub => {
                // Both operations overflow only if x and the result differ
                // in sign. For add y must also differ from the result, for
                // subtract y must differ from x.
                let x = read(self.left, &mut emit);
                let add = matches!(self.check, Check::Add);
                let value = emit(if add { ADD } else { SUB }, x, y);
                let changed = emit(XOR, x, value);
                let other = emit(XOR, y, if add { value } else { x });
                let both = emit(AND, changed, other);
                let zero = emit(CONST, I64, 0);
                emit(SLT, both, zero)
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::Label;

    fn binary(op: Bin) -> MirFunc {
        let mut f = MirFunc::new("helper");
        f.params = vec![ValueId(1), ValueId(0)];
        f.types = vec![Ty::I64; 3];
        f.ret_ty = Some(Ty::I64);
        f.blocks[0].insts.push(Inst::Bin {
            dest: ValueId(2), op, ty: Ty::I64, lhs: ValueId(1), rhs: ValueId(0),
        });
        f.blocks[0].term = Some(Terminator::Return {
            lo: Some(ValueId(2)), hi: None, more: vec![],
        });
        f
    }

    // Interpret just the nontrapping wire operations independently of the
    // producer. Real parameter IDs differ in the caller and the callee.
    fn fails(g: Guard, x: i64, y: i64) -> bool {
        let mut values = vec![y, 42, x];
        let mut words = vec![];
        let mut next = 3;
        let condition = g.emit(&mut words, &mut next, &[2, 0]);
        assert_eq!(words.len() as i64, 3 * (next - 3));
        for record in words.chunks_exact(3) {
            if record[0] == 1 {
                assert_eq!(record[1], 3);
                values.push(record[2]);
                continue;
            }
            let a = values[record[1] as usize];
            let b = values[record[2] as usize];
            values.push(match record[0] {
                20 => a.wrapping_add(b),
                21 => a.wrapping_sub(b),
                22 => a.wrapping_mul(b),
                23 => i64::from(a == b),
                24 => i64::from(a < b),
                25 => a & b,
                26 => a | b,
                27 => a ^ b,
                28 => i64::from(a != b),
                35 => i64::from((a as u64) >= b as u64),
                37 => a >> b,
                45 => ((i128::from(a) * i128::from(b)) >> 64) as i64,
                tag => panic!("unexpected guard opcode {tag}"),
            });
        }
        assert_eq!(condition, next - 1);
        assert!(matches!(values[condition as usize], 0 | 1));
        values[condition as usize] == 1
    }

    #[test]
    fn failure_bits_match_checked_arithmetic() {
        let values = [
            i64::MIN, i64::MIN + 1, -3037000500, -64, -2, -1, 0, 1, 2, 63, 64, 65,
            3037000499, 3037000500, i64::MAX - 1, i64::MAX,
        ];
        for op in [Bin::Add, Bin::Sub, Bin::Mul, Bin::Shl, Bin::Shr, Bin::Div, Bin::Rem] {
            let f = binary(op);
            f.verify().unwrap();
            let g = guard(&f).unwrap();
            assert_eq!(g.site, 2);
            for x in values {
                for y in values {
                    let expected = match op {
                        Bin::Add => x.checked_add(y).is_none(),
                        Bin::Sub => x.checked_sub(y).is_none(),
                        Bin::Mul => x.checked_mul(y).is_none(),
                        Bin::Shl | Bin::Shr => !(0..64).contains(&y),
                        Bin::Div => x.checked_div(y).is_none(),
                        Bin::Rem => y == 0,
                        _ => unreachable!(),
                    };
                    assert_eq!(fails(g, x, y), expected, "{x} {op:?} {y}");
                }
            }
        }
    }

    #[test]
    fn constant_offsets_use_one_comparison() {
        for op in [Bin::Add, Bin::Sub] {
            for n in [i64::MIN, -2, -1, 0, 1, 2, i64::MAX] {
                let mut f = binary(op);
                let dest = f.params.pop().unwrap();
                f.blocks[0].insts.insert(0, Inst::Const { dest, c: MirConst::I64(n) });
                let g = guard(&f).unwrap();
                let mut words = Vec::new();
                let mut next = 1;
                g.emit(&mut words, &mut next, &[0]);
                assert_eq!(next, 3);
                for x in [i64::MIN, i64::MIN + 1, -2, -1, 0, 1, 2, i64::MAX - 1, i64::MAX] {
                    let result = if op == Bin::Add { x.checked_add(n) } else { x.checked_sub(n) };
                    assert_eq!(fails(g, x, 0), result.is_none(), "{x} {op:?} {n}");
                }
            }
        }
    }

    #[test]
    fn literals_on_either_side_and_unary_negation() {
        for (pos, n) in [(0, i64::MIN), (1, -1)] {
            let mut f = binary(Bin::Div);
            let dest = f.params.remove(pos);
            f.blocks[0].insts.insert(0, Inst::Const { dest, c: MirConst::I64(n) });
            f.verify().unwrap();
            let g = guard(&f).unwrap();
            assert!(fails(g, if pos == 0 { -1 } else { i64::MIN }, 17));
            assert!(!fails(g, 1, 17));
        }
        let mut f = binary(Bin::Sub);
        f.blocks[0].insts[0] = Inst::Unary {
            dest: ValueId(2), op: MirUnaryOp::Neg, src: ValueId(1),
        };
        let g = guard(&f).unwrap();
        assert!(fails(g, i64::MIN, 0));
        assert!(!fails(g, i64::MIN + 1, 0));
    }

    #[test]
    fn reject_other_operations_hidden_effects_and_nonlocal_inputs() {
        assert!(guard(&binary(Bin::Pow)).is_none());
        assert!(guard(&binary(Bin::Xor)).is_none());
        let mut f = binary(Bin::Add);
        f.types.push(Ty::I64);
        for inst in [
            Inst::Call { dest: ValueId(3), target: Label(4), args: vec![], dest_hi: None, dest_more: vec![] },
            Inst::Bin { dest: ValueId(3), op: Bin::Div, ty: Ty::I64, lhs: ValueId(0), rhs: ValueId(1) },
        ] {
            f.blocks[0].insts.insert(0, inst);
            assert!(guard(&f).is_none());
            f.blocks[0].insts.remove(0);
        }
        f.params.pop();
        assert!(guard(&f).is_none());
        f.params.push(ValueId(0));
        f.types[0] = Ty::HeapRef;
        assert!(guard(&f).is_none());
        f.types[0] = Ty::I64;
        f.cleanup = Some(Box::new(MirFunc::new("cleanup")));
        assert!(guard(&f).is_none());
    }
}
