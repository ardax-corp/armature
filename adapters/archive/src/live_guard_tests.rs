//! Compare the emitted failure predicate against short-circuiting scalar
//! arithmetic. The wire evaluation itself always runs every instruction.
use super::*;
use compiler::native_mir::ValueId;

pub(super) fn fails(g: &Guard, x: i64, y: i64) -> bool {
    // A nonzero caller base and a hole between arguments make accidental
    // use of callee IDs visible. The second field distinguishes I32 flags
    // from I64 words, even when both happen to hold zero or one.
    let mut values = vec![(y, false), (42, false), (x, false)];
    let mut words = Vec::new();
    let mut next = 3;
    let mut slots = vec![2, 0];
    let condition = g.emit(&mut words, &mut next, &mut slots);
    assert_eq!(slots, [2, 0]);
    assert_eq!(words.len() as i64, 3 * (next - 3));
    for record in words.chunks_exact(3) {
        let tag = record[0];
        if tag == 1 {
            assert_eq!(record[1], 3);
            values.push((record[2], false));
            continue;
        }
        let (a, flag) = values[record[1] as usize];
        let (b, other) = values[record[2] as usize];
        assert_eq!(flag, other, "mixed widths at opcode {tag}");
        assert!(!flag || matches!(tag, 25..=27), "expected I64 operands at opcode {tag}");
        let value = match tag {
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
            36 => a.wrapping_shl(b as u32),
            37 => a.wrapping_shr(b as u32),
            // Raw signed operations are total, including zero and MIN/-1.
            41 => if b == 0 { -1 } else { a.wrapping_div(b) },
            43 => if b == 0 { a } else { a.wrapping_rem(b) },
            45 => ((i128::from(a) * i128::from(b)) >> 64) as i64,
            _ => panic!("unexpected guard opcode {tag}"),
        };
        values.push((value, flag || matches!(tag, 23 | 24 | 28 | 35)));
    }
    assert!((3..next).contains(&condition));
    let (result, flag) = values[condition as usize];
    assert!(flag && matches!(result, 0 | 1));
    result == 1
}

fn bin(dest: u32, op: Bin, lhs: u32, rhs: u32) -> Inst {
    Inst::Bin { dest: ValueId(dest), op, ty: Ty::I64, lhs: ValueId(lhs), rhs: ValueId(rhs) }
}

fn literal(dest: u32, n: i64) -> Inst {
    Inst::Const { dest: ValueId(dest), c: MirConst::I64(n) }
}

fn sequence(insts: Vec<Inst>, result: u32) -> Guard {
    let mut f = MirFunc::new("sequence");
    f.params = vec![ValueId(1), ValueId(0)];
    f.types = vec![Ty::I64; 2 + insts.len()];
    f.ret_ty = Some(Ty::I64);
    f.blocks[0].insts = insts;
    f.blocks[0].term = Some(Terminator::Return {
        lo: Some(ValueId(result)), hi: None, more: vec![],
    });
    f.verify().unwrap();
    guard(&f).unwrap()
}

fn compare(g: &Guard, reference: impl Fn(i64, i64) -> Option<i64>) {
    let values = [
        i64::MIN, i64::MIN + 1, -4_294_967_296, -65, -64, -2, -1, 0, 1, 2, 31, 32,
        62, 63, 64, 65, 3_037_000_499, 3_037_000_500, 4_294_967_296, i64::MAX - 1, i64::MAX,
    ];
    for x in values {
        for y in values {
            assert_eq!(fails(g, x, y), reference(x, y).is_none(), "x={x}, y={y}");
        }
    }
}

#[test]
fn dependent_arithmetic_and_negation() {
    let g = sequence(vec![
        literal(2, 1),
        bin(3, Bin::Add, 1, 2),
        bin(4, Bin::Mul, 3, 0),
        Inst::Unary { dest: ValueId(5), op: MirUnaryOp::Neg, src: ValueId(4) },
        literal(6, i64::MIN),
        bin(7, Bin::Sub, 6, 5),
    ], 7);
    compare(&g, |x, y| i64::MIN.checked_sub(x.checked_add(1)?.checked_mul(y)?.checked_neg()?));
}

#[test]
fn two_paths_from_one_value_rejoin_after_bitwise_operations() {
    let g = sequence(vec![
        bin(2, Bin::Xor, 1, 0),
        bin(3, Bin::BitAnd, 2, 1),
        bin(4, Bin::BitOr, 2, 0),
        bin(5, Bin::Sub, 3, 0),
        bin(6, Bin::Add, 4, 1),
        bin(7, Bin::Mul, 5, 6),
    ], 7);
    compare(&g, |x, y| {
        let shared = x ^ y;
        (shared & x).checked_sub(y)?.checked_mul((shared | y).checked_add(x)?)
    });
}

#[test]
fn intermediate_signed_division_and_remainder_use_coil_exception_rules() {
    for op in [Bin::Div, Bin::Rem] {
        let g = sequence(vec![bin(2, op, 1, 0), literal(3, 1), bin(4, Bin::Add, 2, 3)], 4);
        compare(&g, |x, y| {
            if y == 0 { return None; }
            let v = if op == Bin::Div { x.checked_div(y)? } else { x.checked_rem(y).unwrap_or(0) };
            v.checked_add(1)
        });
        assert!(fails(&g, 3, 0));
        assert_eq!(fails(&g, i64::MIN, -1), op == Bin::Div);
    }
}

#[test]
fn shifts_check_the_whole_count_before_masking() {
    let g = sequence(vec![
        bin(2, Bin::Shl, 1, 0),
        bin(3, Bin::Shr, 2, 0),
        bin(4, Bin::Add, 3, 1),
    ], 4);
    compare(&g, |x, y| {
        let bits = u32::try_from(y).ok()?;
        x.checked_shl(bits)?.checked_shr(bits)?.checked_add(x)
    });
}

#[test]
fn unused_checks_remain_observable_even_when_returning_a_parameter() {
    let g = sequence(vec![
        literal(2, 1),
        bin(3, Bin::Add, 1, 2),
        bin(4, Bin::Div, 2, 0),
    ], 1);
    compare(&g, |x, y| {
        x.checked_add(1)?;
        1_i64.checked_div(y)?;
        Some(x)
    });
}

#[test]
fn trailing_bitwise_results_leave_the_failure_flag_intact() {
    let g = sequence(vec![
        literal(2, i64::MIN),
        bin(3, Bin::Sub, 1, 2),
        bin(4, Bin::BitAnd, 3, 0),
        bin(5, Bin::Xor, 4, 1),
    ], 5);
    compare(&g, |x, y| Some((x.checked_sub(i64::MIN)? & y) ^ x));
}
