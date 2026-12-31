//! Check straight-line integer helpers before entering them with a live
//! owner. The predicate only decides whether to release first. The real
//! helper is responsible for reporting the first failing operation.
use compiler::native_mir::{
    MirBinOp as Bin, MirConst, MirFunc, MirInst as Inst, MirTy as Ty, MirUnaryOp, Terminator,
};

#[derive(Clone, Copy)]
enum Input {
    Slot(usize),
    Literal(i64),
}

struct Step {
    tag: i64,
    left: Input,
    right: Input,
    used: bool,
}

pub(super) struct Guard {
    pub site: i64,
    steps: Vec<Step>,
}

// Assign consecutive slots to the arguments followed by nonliteral results.
// The mapping is built once per helper, then reused at every call site.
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
    if !more.is_empty() || f.ty(*result) != Ty::I64 { return None; }
    let mut values = vec![None; f.types.len()];
    for (i, v) in f.params.iter().enumerate() {
        if f.ty(*v) == Ty::I64 { values[v.index()] = Some(Input::Slot(i)); }
    }
    let mut steps: Vec<Step> = Vec::with_capacity(b.insts.len());
    let mut site = None;
    for op in &b.insts {
        let dest = op.dest();
        if f.ty(dest) != Ty::I64 || values[dest.index()].is_some() { return None; }
        let (tag, left, right) = match op {
            Inst::Const { c: MirConst::I64(n), .. } => {
                values[dest.index()] = Some(Input::Literal(*n));
                continue;
            }
            Inst::Bin { op, ty: Ty::I64, lhs, rhs, .. } => {
                let tag = match op {
                    Bin::Add => ADD, Bin::Sub => SUB, Bin::Mul => MUL,
                    Bin::Shl => SHL, Bin::Shr => ASHR, Bin::Div => DIV, Bin::Rem => REM,
                    Bin::BitAnd => AND, Bin::BitOr => OR, Bin::Xor => XOR,
                    _ => return None,
                };
                (tag, values[lhs.index()]?, values[rhs.index()]?)
            }
            Inst::Unary { op: MirUnaryOp::Neg, src, .. } =>
                (SUB, Input::Literal(0), values[src.index()]?),
            _ => return None,
        };
        if !matches!(tag, AND | OR | XOR) { site.get_or_insert(i64::from(dest.0)); }
        for operand in [left, right] {
            if let Input::Slot(i) = operand && i >= f.params.len() {
                steps[i - f.params.len()].used = true;
            }
        }
        values[dest.index()] = Some(Input::Slot(f.params.len() + steps.len()));
        steps.push(Step { tag, left, right, used: false });
    }
    values[result.index()]?;
    Some(Guard { site: site?, steps })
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
const SHL: i64 = 36;
const DIV: i64 = 41;
const REM: i64 = 43;
const ASHR: i64 = 37;
const SMUL_HIGH: i64 = 45;

impl Guard {
    // The final result is computed by the real helper. Reuse the vector
    // of caller arguments for earlier intermediate IDs during emission.
    pub fn scratch(&self) -> usize { self.steps.len() - 1 }

    pub fn emit(&self, out: &mut Vec<i64>, next: &mut i64, slots: &mut Vec<i64>) -> i64 {
        let mut emit = |tag, a, b| {
            let id = *next;
            out.extend([tag, a, b]);
            *next += 1;
            id
        };
        let arguments = slots.len();
        let mut failed = None;
        for (pos, step) in self.steps.iter().enumerate() {
            if !step.used && matches!(step.tag, AND | OR | XOR) {
                if pos < self.scratch() { slots.push(0); }
                continue;
            }
            let mut read = |v| match v {
                Input::Slot(i) => slots[i],
                Input::Literal(n) => emit(CONST, I64, n),
            };
            // A constant offset needs one comparison. A wider delta
            // allows subtraction of MIN during compilation.
            let offset = match (step.tag, step.left, step.right) {
                (ADD, Input::Slot(i), Input::Literal(n))
                | (ADD, Input::Literal(n), Input::Slot(i)) => Some((i, i128::from(n))),
                (SUB, Input::Slot(i), Input::Literal(n)) => Some((i, -i128::from(n))),
                _ => None,
            };
            // Raw wire arithmetic is total, including division by zero and
            // masked shifts. After any failure the accumulated flag stays
            // true regardless of all later intermediate values.
            let product = step.tag == MUL;
            let sum = matches!(step.tag, ADD | SUB) && offset.is_none()
                && !matches!((step.tag, step.left), (SUB, Input::Literal(0)));
            let compute = step.used || product || sum;
            let x = if compute || step.tag == DIV { read(step.left) } else { 0 };
            let y = if compute || offset.is_none() { read(step.right) } else { 0 };
            let value = if compute { emit(step.tag, x, y) } else { 0 };
            // An unread result never needs a slot on the wire. Keep
            // positional indexing for the remaining intermediate results.
            if pos < self.scratch() { slots.push(value); }
            let bit = if let Some((i, delta)) = offset {
                let input = slots[i];
                if delta >= 0 {
                    let max = emit(CONST, I64, (i128::from(i64::MAX) - delta) as i64);
                    emit(SLT, max, input)
                } else {
                    let min = emit(CONST, I64, (i128::from(i64::MIN) - delta) as i64);
                    emit(SLT, input, min)
                }
            } else {
                match step.tag {
                    AND | OR | XOR => continue,
                    SHL | ASHR => {
                        let width = emit(CONST, I64, 64);
                        emit(UGE, y, width)
                    }
                    REM => {
                        let zero = emit(CONST, I64, 0);
                        emit(EQ, y, zero)
                    }
                    DIV => {
                        let zero = emit(CONST, I64, 0);
                        let empty = emit(EQ, y, zero);
                        let min = emit(CONST, I64, i64::MIN);
                        let neg = emit(CONST, I64, -1);
                        let low = emit(EQ, x, min);
                        let minus_one = emit(EQ, y, neg);
                        let overflow = emit(AND, low, minus_one);
                        emit(OR, empty, overflow)
                    }
                    MUL => {
                        let bits = emit(CONST, I64, 63);
                        let sign = emit(ASHR, value, bits);
                        let high = emit(SMUL_HIGH, x, y);
                        emit(NE, high, sign)
                    }
                    SUB if !sum => {
                        let min = emit(CONST, I64, i64::MIN);
                        emit(EQ, y, min)
                    }
                    ADD | SUB => {
                        let changed = emit(XOR, x, value);
                        let other = emit(XOR, y, if step.tag == ADD { value } else { x });
                        let both = emit(AND, changed, other);
                        let zero = emit(CONST, I64, 0);
                        emit(SLT, both, zero)
                    }
                    _ => unreachable!(),
                }
            };
            failed = Some(match failed {
                None => bit,
                Some(previous) => emit(OR, previous, bit),
            });
        }
        slots.truncate(arguments);
        failed.expect("guard contains a checked operation")
    }
}

#[cfg(test)]
#[path = "live_guard_tests.rs"]
mod sequence_tests;

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::{Label, ValueId};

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

    use super::sequence_tests::fails;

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
                    assert_eq!(fails(&g, x, y), expected, "{x} {op:?} {y}");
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
                g.emit(&mut words, &mut next, &mut vec![0]);
                assert_eq!(next, 3);
                for x in [i64::MIN, i64::MIN + 1, -2, -1, 0, 1, 2, i64::MAX - 1, i64::MAX] {
                    let result = if op == Bin::Add { x.checked_add(n) } else { x.checked_sub(n) };
                    assert_eq!(fails(&g, x, 0), result.is_none(), "{x} {op:?} {n}");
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
            assert!(fails(&g, if pos == 0 { -1 } else { i64::MIN }, 17));
            assert!(!fails(&g, 1, 17));
        }
        let mut f = binary(Bin::Sub);
        f.blocks[0].insts[0] = Inst::Unary {
            dest: ValueId(2), op: MirUnaryOp::Neg, src: ValueId(1),
        };
        let g = guard(&f).unwrap();
        assert!(fails(&g, i64::MIN, 0));
        assert!(!fails(&g, i64::MIN + 1, 0));
    }

    #[test]
    fn reject_other_operations_hidden_effects_and_nonlocal_inputs() {
        assert!(guard(&binary(Bin::Pow)).is_none());
        assert!(guard(&binary(Bin::Xor)).is_none());
        let mut f = binary(Bin::Add);
        f.types.push(Ty::I64);
        for inst in [
            Inst::Call { dest: ValueId(3), target: Label(4), args: vec![], dest_hi: None, dest_more: vec![] },
            Inst::Bin { dest: ValueId(3), op: Bin::Pow, ty: Ty::I64, lhs: ValueId(0), rhs: ValueId(1) },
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
