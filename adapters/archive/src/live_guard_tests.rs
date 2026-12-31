//! Compare the emitted failure predicate against short-circuiting scalar
//! arithmetic. The wire evaluation itself always runs every instruction.
use super::*;
use compiler::native_mir::{BlockId, MirBlock, MirCmpOp as Cmp, ValueId};

#[derive(Debug, PartialEq, Eq, Clone, Copy)]
enum Width { Bool, I32, I64 }
use Width::{Bool, I32, I64};

pub(super) fn fails(g: &Guard, x: i64, y: i64) -> bool {
    evaluate(g, (x, I64), (y, I64))
}

fn evaluate(g: &Guard, x: (i64, Width), y: (i64, Width)) -> bool {
    // Reverse the caller IDs and leave a gap to detect uses of callee IDs.
    let mut values = vec![y, (42, I64), x];
    let mut words = Vec::new();
    let mut next = 3;
    let mut slots = vec![2, 0];
    let condition = g.emit(&mut words, &mut next, &mut slots);
    assert_eq!(slots, [2, 0]);
    let mut stream = words.into_iter();
    while let Some(tag) = stream.next() {
        let operand = stream.next().unwrap();
        if tag == 1 {
            let width = match operand {
                1 => Bool,
                2 => I32,
                3 => I64,
                _ => panic!("unexpected constant type {operand}"),
            };
            values.push((stream.next().unwrap(), width));
            continue;
        }
        let (a, width) = values[operand as usize];
        if tag == 70 {
            assert_eq!(width, I32);
            values.push((i64::from(a as u32), I64));
            continue;
        }
        if tag == 72 {
            assert_eq!(width, Bool);
            assert!(matches!(a, 0 | 1));
            values.push((a, I32));
            continue;
        }
        let (b, other) = values[stream.next().unwrap() as usize];
        assert_eq!(width, other, "mixed widths at opcode {tag}");
        assert!(width == I64 || matches!(tag, 23 | 25..=28), "expected I64 at {tag}");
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
            29 => i64::from((a as u64) < b as u64),
            30 => i64::from(a <= b),
            31 => i64::from((a as u64) <= b as u64),
            32 => i64::from(a > b),
            33 => i64::from((a as u64) > b as u64),
            34 => i64::from(a >= b),
            35 => i64::from((a as u64) >= b as u64),
            36 => a.wrapping_shl(b as u32),
            37 => a.wrapping_shr(b as u32),
            // Raw signed operations are total, including zero and MIN/-1.
            41 => if b == 0 { -1 } else { a.wrapping_div(b) },
            43 => if b == 0 { a } else { a.wrapping_rem(b) },
            45 => ((i128::from(a) * i128::from(b)) >> 64) as i64,
            _ => panic!("unexpected guard opcode {tag}"),
        };
        let result = if matches!(tag, 23 | 24 | 28..=35) { I32 } else { width };
        values.push((value, result));
    }
    assert_eq!(values.len() as i64, next);
    assert!((3..next).contains(&condition));
    let (result, width) = values[condition as usize];
    assert!(width == I32 && matches!(result, 0 | 1));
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

fn signed_power(base: i64, exponent: i64) -> Option<i64> {
    if exponent < 0 { return None; }
    // Beyond 63 only -1, 0 and 1 can fit. Preserve parity without
    // truncating a wide exponent into checked_pow's u32 argument.
    let n = if exponent > 63 { 64 + (exponent & 1) } else { exponent };
    base.checked_pow(n as u32)
}

#[test]
fn signed_power_checks_full_exponents_and_only_needed_products() {
    let g = sequence(vec![bin(2, Bin::Pow, 1, 0)], 2);
    compare(&g, signed_power);
    for (x, y) in [
        (i64::MIN, 1), (-2, 63), (2, 63), (0, 0), (0, 64), (-1, i64::MAX),
        (1, i64::MIN), (0, -1), (-1, -2), (2, 1 << 32), (-2, (1 << 32) + 1),
        (-2_097_152, 3), (2_097_152, 3), (3, 39), (3, 40),
    ] {
        assert_eq!(fails(&g, x, y), signed_power(x, y).is_none(), "{x}^{y}");
    }
}

#[test]
fn power_results_feed_checked_consumers() {
    // Division distinguishes 0, -1 and 1 even at exponents above u32::MAX.
    let g = sequence(vec![
        bin(2, Bin::Pow, 1, 0), literal(3, i64::MIN), bin(4, Bin::Div, 3, 2),
    ], 4);
    compare(&g, |x, y| i64::MIN.checked_div(signed_power(x, y)?));
    for n in [i64::MIN, -1, 0, 1, 2, 3, 31, 62, 63, 64, 1 << 32, i64::MAX] {
        let g = sequence(vec![
            literal(2, n), bin(3, Bin::Pow, 1, 2), bin(4, Bin::Add, 3, 0),
        ], 4);
        compare(&g, |x, y| signed_power(x, n)?.checked_add(y));
    }
}

#[test]
fn trivial_power_bases_and_literal_exponents_skip_unnecessary_products() {
    for base in [-1, 0, 1] {
        let g = sequence(vec![
            literal(2, base), bin(3, Bin::Pow, 2, 1), bin(4, Bin::Div, 0, 3),
        ], 4);
        assert!(!g.steps.iter().any(|step| step.tag == MUL));
        compare(&g, |x, y| y.checked_div(signed_power(base, x)?));
    }
    for (n, products) in [(0, 0), (1, 0), (2, 1), (3, 2), (4, 2), (64, 6), (i64::MAX, 7)] {
        let g = sequence(vec![
            literal(2, n), bin(3, Bin::Pow, 1, 2), bin(4, Bin::Add, 3, 0),
        ], 4);
        assert_eq!(g.steps.iter().filter(|step| step.tag == MUL).count(), products);
    }
}

#[test]
fn inactive_power_masks_negative_exponents_and_overflow() {
    let mut f = graph(3, 4);
    f.types[2] = Ty::Bool;
    f.blocks[0].insts.push(comparison(2, Cmp::Lt, 1, 0));
    f.blocks[0].term = Some(branch(2, 1, 2));
    f.blocks[1].insts.push(bin(3, Bin::Pow, 1, 0));
    f.blocks[1].term = Some(ret(3));
    f.blocks[2].term = Some(ret(1));
    f.verify().unwrap();
    let g = guard(&f).unwrap();
    compare(&g, |x, y| if x < y { signed_power(x, y) } else { Some(x) });
    assert!(!fails(&g, 2, -1));
    assert!(!fails(&g, i64::MAX, 2));
    assert!(fails(&g, -2, -1));
    assert!(fails(&g, 2, 63));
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

fn graph(blocks: u32, types: usize) -> MirFunc {
    let mut f = MirFunc::new("branches");
    f.params = vec![ValueId(1), ValueId(0)];
    f.types = vec![Ty::I64; types];
    f.ret_ty = Some(Ty::I64);
    f.blocks.extend((1..blocks).map(|n| MirBlock::new(BlockId(n))));
    f
}

fn comparison(dest: u32, op: Cmp, lhs: u32, rhs: u32) -> Inst {
    Inst::Cmp { dest: ValueId(dest), op, ty: Ty::I64, lhs: ValueId(lhs), rhs: ValueId(rhs) }
}

fn branch(cond: u32, yes: u32, no: u32) -> Terminator {
    Terminator::Br { cond: ValueId(cond), taken: BlockId(yes), not_taken: BlockId(no) }
}

fn ret(id: u32) -> Terminator {
    Terminator::Return { lo: Some(ValueId(id)), hi: None, more: vec![] }
}

#[test]
fn only_the_taken_return_path_can_fail() {
    for op in [Cmp::Eq, Cmp::Ne, Cmp::Lt, Cmp::Le, Cmp::Gt, Cmp::Ge,
               Cmp::ULt, Cmp::ULe, Cmp::UGt, Cmp::UGe] {
        let mut f = graph(3, 6);
        f.types[2] = Ty::Bool;
        f.blocks[0].insts.push(comparison(2, op, 1, 0));
        f.blocks[0].term = Some(branch(2, 2, 1));
        f.blocks[1].term = Some(ret(1));
        // A constant overflow exposes both false positives and false negatives.
        f.blocks[2].insts = vec![literal(3, i64::MAX), literal(4, 1), bin(5, Bin::Add, 3, 4)];
        f.blocks[2].term = Some(ret(5));
        f.verify().unwrap();
        compare(&guard(&f).unwrap(), |x, y| {
            let (a, b) = (x as u64, y as u64);
            let taken = match op {
                Cmp::Eq => x == y, Cmp::Ne => x != y,
                Cmp::Lt => x < y, Cmp::Le => x <= y,
                Cmp::Gt => x > y, Cmp::Ge => x >= y,
                Cmp::ULt => a < b, Cmp::ULe => a <= b,
                Cmp::UGt => a > b, Cmp::UGe => a >= b,
            };
            (!taken).then_some(x)
        });
    }
}

fn phi(dest: u32, edges: [(u32, u32); 2]) -> Inst {
    Inst::Phi {
        dest: ValueId(dest), ty: Ty::I64,
        args: edges.map(|(b, v)| (BlockId(b), ValueId(v))).to_vec(),
    }
}

#[test]
fn nested_joins_before_their_predecessors_feed_checked_multiply() {
    // bb1 is the outer join, bb2 the inner join. Phi inputs deliberately
    // list their predecessors in opposite orders.
    let mut f = graph(7, 12);
    f.types[3] = Ty::Bool;
    f.types[4] = Ty::Bool;
    f.blocks[0].insts = vec![literal(2, 0), comparison(3, Cmp::Lt, 1, 2)];
    f.blocks[0].term = Some(branch(3, 3, 4));
    f.blocks[3].insts.push(comparison(4, Cmp::Le, 0, 2));
    f.blocks[3].term = Some(branch(4, 5, 6));
    for (block, inst, dest) in [
        (4, bin(5, Bin::Add, 1, 0), 1),
        (5, bin(6, Bin::Div, 1, 0), 2),
        (6, bin(7, Bin::Sub, 1, 0), 2),
        (2, phi(8, [(6, 7), (5, 6)]), 1),
    ] {
        f.blocks[block].insts.push(inst);
        f.blocks[block].term = Some(Terminator::Jump { dest: BlockId(dest) });
    }
    f.blocks[1].insts = vec![phi(9, [(2, 8), (4, 5)]), literal(10, 2), bin(11, Bin::Mul, 9, 10)];
    f.blocks[1].term = Some(ret(11));
    f.verify().unwrap();
    let g = guard(&f).unwrap();
    compare(&g, |x, y| {
        let value = if x >= 0 { x.checked_add(y)? }
            else if y <= 0 { x.checked_div(y)? }
            else { x.checked_sub(y)? };
        value.checked_mul(2)
    });
    assert!(!fails(&g, 1, 0)); // inactive division by zero
    assert!(!fails(&g, i64::MIN, -4)); // inactive addition overflow
    assert!(fails(&g, i64::MAX, 0)); // only the final multiply fails
}

#[test]
fn cycles_in_a_helper_with_a_checked_exit_are_rejected() {
    let mut f = graph(3, 4);
    f.types[2] = Ty::Bool;
    f.blocks[0].term = Some(Terminator::Jump { dest: BlockId(1) });
    f.blocks[1].insts.push(comparison(2, Cmp::Eq, 1, 0));
    f.blocks[1].term = Some(branch(2, 1, 2));
    f.blocks[2].insts.push(bin(3, Bin::Add, 1, 0));
    f.blocks[2].term = Some(ret(3));
    f.verify().unwrap();
    assert!(guard(&f).is_none());
}

#[test]
fn boolean_parameter_and_join_preserve_the_selected_path() {
    // if (if x < 0 { enabled } else { false }) { x / 0 } else { x }
    let mut f = graph(6, 7);
    for id in [0, 3, 4, 5] { f.types[id] = Ty::Bool; }
    f.blocks[0].insts = vec![literal(2, 0), comparison(3, Cmp::Lt, 1, 2)];
    f.blocks[0].term = Some(branch(3, 1, 2));
    f.blocks[1].term = Some(Terminator::Jump { dest: BlockId(3) });
    f.blocks[2].insts.push(Inst::Const { dest: ValueId(4), c: MirConst::Bool(false) });
    f.blocks[2].term = Some(Terminator::Jump { dest: BlockId(3) });
    f.blocks[3].insts.push(Inst::Phi {
        dest: ValueId(5), ty: Ty::Bool,
        args: vec![(BlockId(1), ValueId(0)), (BlockId(2), ValueId(4))],
    });
    f.blocks[3].term = Some(branch(5, 4, 5));
    f.blocks[4].insts.push(bin(6, Bin::Div, 1, 2));
    f.blocks[4].term = Some(ret(6));
    f.blocks[5].term = Some(ret(1));
    f.verify().unwrap();
    let g = guard(&f).unwrap();
    for enabled in [false, true] {
        for x in [i64::MIN, -1, 0, i64::MAX] {
            assert_eq!(evaluate(&g, (x, I64), (i64::from(enabled), Bool)),
                       enabled && x < 0);
        }
    }
}

#[test]
fn nested_boolean_selects_return_value_for_later_check() {
    // return (if enabled { x + 1 } else { x }) * 2
    let mut child = graph(3, 4);
    child.types[0] = Ty::Bool;
    child.blocks[0].term = Some(branch(0, 1, 2));
    child.blocks[1].insts = vec![literal(2, 1), bin(3, Bin::Add, 1, 2)];
    child.blocks[1].term = Some(ret(3));
    child.blocks[2].term = Some(ret(1));
    child.verify().unwrap();
    let inner = template(&child, &HashMap::new(), &mut Some(0), true).unwrap();
    let size = inner.steps.len();
    let children = HashMap::from([(7, inner)]);
    let mut caller = graph(1, 5);
    caller.types[0] = Ty::Bool;
    caller.blocks[0].insts = vec![
        Inst::Call {
            dest: ValueId(2), target: compiler::native_mir::Label(7),
            args: caller.params.clone(), dest_hi: None, dest_more: vec![],
        },
        literal(3, 2), bin(4, Bin::Mul, 2, 3),
    ];
    caller.blocks[0].term = Some(ret(4));
    caller.verify().unwrap();
    let mut insufficient = Some(size - 1);
    assert!(template(&caller, &children, &mut insufficient, false).is_none());
    assert_eq!(insufficient, None);
    let plan = template(&caller, &children, &mut Some(size), false).unwrap();
    let g = finish(&caller, plan).unwrap();
    for enabled in [0, 1] {
        for x in [i64::MIN, i64::MIN / 2 - 1, -1, 0, i64::MAX / 2, i64::MAX] {
            let expected = x.checked_add(enabled).and_then(|n| n.checked_mul(2));
            assert_eq!(evaluate(&g, (x, I64), (enabled, Bool)), expected.is_none());
        }
    }
}

#[test]
fn boolean_returns_control_selection_and_word_conversion() {
    // predicate(x,y) = if !x { !y } else { x + 1 < y }
    let mut child = graph(3, 7);
    child.ret_ty = Some(Ty::Bool);
    for i in [2, 3, 6] { child.types[i] = Ty::Bool; }
    child.blocks[0].insts.push(Inst::Unary {
        dest: ValueId(2), op: MirUnaryOp::Not, src: ValueId(1),
    });
    child.blocks[0].term = Some(branch(2, 1, 2));
    child.blocks[1].insts.push(Inst::Unary {
        dest: ValueId(3), op: MirUnaryOp::Not, src: ValueId(0),
    });
    child.blocks[1].term = Some(ret(3));
    child.blocks[2].insts = vec![literal(4, 1), bin(5, Bin::Add, 1, 4), comparison(6, Cmp::Lt, 5, 0)];
    child.blocks[2].term = Some(ret(6));
    child.verify().unwrap();
    let inner = template(&child, &HashMap::new(), &mut Some(0), true).unwrap();
    let children = HashMap::from([(7, inner)]);
    let mut caller = graph(1, 9);
    for i in [2, 3, 4, 5] { caller.types[i] = Ty::Bool; }
    for op in [Bin::BitAnd, Bin::BitOr] {
        caller.blocks[0].insts = vec![
            Inst::Call {
                dest: ValueId(2), target: compiler::native_mir::Label(7),
                args: caller.params.clone(), dest_hi: None, dest_more: vec![],
            },
            comparison(3, Cmp::Lt, 1, 0),
            Inst::Unary { dest: ValueId(4), op: MirUnaryOp::Not, src: ValueId(3) },
            Inst::Bin { dest: ValueId(5), ty: Ty::Bool, op, lhs: ValueId(2), rhs: ValueId(4) },
            Inst::Cast { dest: ValueId(6), kind: super::super::Cast::Word, to: Ty::I64, src: ValueId(5) },
            Inst::Select { dest: ValueId(7), ty: Ty::I64, cond: ValueId(2), then: ValueId(6), els: ValueId(0) },
            bin(8, Bin::Div, 1, 7),
        ];
        caller.blocks[0].term = Some(ret(8));
        caller.verify().unwrap();
        let plan = template(&caller, &children, &mut Some(100), false).unwrap();
        compare(&finish(&caller, plan).unwrap(), |x, y| {
            let p = if x == 0 { y == 0 } else { x.checked_add(1)? < y };
            let bit = if op == Bin::BitAnd { p && x >= y } else { p || x >= y };
            x.checked_div(if p { i64::from(bit) } else { y })
        });
    }
}

fn host(native_id: u16, dest: u32, args: &[u32]) -> Inst {
    Inst::HostInvoke {
        native_id, dest: ValueId(dest), args: args.iter().copied().map(ValueId).collect(),
        dest_hi: None, layout: 0,
    }
}

#[test]
fn floating_hosts_are_safe_in_a_leaf_but_never_replayed_as_integer_guards() {
    let mut f = graph(1, 5);
    f.types[2] = Ty::F64;
    f.types[3] = Ty::F64;
    f.blocks[0].insts = vec![
        host(common::FFI_F32_FROM_BITS_ID, 2, &[0]),
        host(common::NUM_SQRT_ID, 3, &[2]),
        host(common::FFI_F32_BITS_ID, 4, &[3]),
    ];
    f.blocks[0].term = Some(ret(4));
    f.verify().unwrap();
    assert!(super::super::live_calls::safe(&f));
    let plan = template(&f, &HashMap::new(), &mut Some(100), true).unwrap();
    assert!(plan.steps.is_empty() && matches!(plan.result, Input::Runtime));
}

#[test]
fn integer_hosts_are_total_but_require_the_exact_pure_signature() {
    use super::super::live_calls::safe;
    for (id, args, result) in [
        (common::NUM_WRAPPING_ADD_ID, &[1, 0][..], Ty::I64),
        (common::NUM_WRAPPING_SUB_ID, &[1, 0], Ty::I64),
        (common::NUM_WRAPPING_MUL_ID, &[1, 0], Ty::I64),
        (common::NUM_WRAPPING_NEG_ID, &[1], Ty::I64),
        (common::NUM_MUL_FITS_ID, &[1, 0], Ty::Bool),
    ] {
        let mut f = graph(1, 3);
        f.types[2] = result;
        f.ret_ty = Some(result);
        f.blocks[0].insts = vec![host(id, 2, args)];
        f.blocks[0].term = Some(ret(2));
        f.verify().unwrap();
        assert!(safe(&f));
        let plan = template(&f, &HashMap::new(), &mut Some(0), false).unwrap();
        assert!(plan.site.is_none() && plan.steps.iter().all(|step| step.when.is_none()));

        let reject = |bad: &MirFunc| {
            assert!(!safe(bad));
            assert!(template(bad, &HashMap::new(), &mut Some(0), false).is_none());
        };
        for v in args.iter().copied().chain([2]) {
            let mut bad = f.clone();
            bad.types[v as usize] = if v == 2 && result == Ty::Bool { Ty::I64 } else { Ty::Bool };
            if v == 2 { bad.ret_ty = Some(bad.types[2]); }
            reject(&bad);
        }
        for variant in 0..5 {
            let mut bad = f.clone();
            let Inst::HostInvoke { native_id, args, layout, dest_hi, .. } = &mut bad.blocks[0].insts[0]
                else { unreachable!() };
            match variant {
                0 => { args.pop(); }
                1 => args.push(ValueId(0)),
                2 => *layout = 7,
                3 => *dest_hi = Some(ValueId(0)),
                _ => *native_id = u16::MAX,
            }
            reject(&bad);
        }
    }
}

#[test]
fn wrapping_arithmetic_feeds_checked_consumers_without_triggering_its_own_failure() {
    let g = sequence(vec![
        host(common::NUM_WRAPPING_MUL_ID, 2, &[1, 0]),
        host(common::NUM_WRAPPING_NEG_ID, 3, &[2]),
        host(common::NUM_WRAPPING_SUB_ID, 4, &[3, 0]),
        host(common::NUM_WRAPPING_ADD_ID, 5, &[4, 1]),
        bin(6, Bin::Add, 5, 1),
    ], 6);
    assert_eq!(g.site, 6);
    compare(&g, |x, y| {
        x.wrapping_mul(y).wrapping_neg().wrapping_sub(y).wrapping_add(x).checked_add(x)
    });
}

#[test]
fn nested_mul_fits_selects_the_checked_path_and_charges_the_copy_budget() {
    let mut child = graph(1, 3);
    child.types[2] = Ty::Bool;
    child.ret_ty = Some(Ty::Bool);
    child.blocks[0].insts = vec![host(common::NUM_MUL_FITS_ID, 2, &[1, 0])];
    child.blocks[0].term = Some(ret(2));
    child.verify().unwrap();
    let plan = template(&child, &HashMap::new(), &mut Some(0), true).unwrap();
    let needed = plan.steps.len();
    let children = HashMap::from([(7, plan)]);
    let mut f = graph(3, 5);
    f.types[2] = Ty::Bool;
    f.blocks[0].insts.push(Inst::Call {
        dest: ValueId(2), target: compiler::native_mir::Label(7),
        args: f.params.clone(), dest_hi: None, dest_more: vec![],
    });
    f.blocks[0].term = Some(branch(2, 1, 2));
    f.blocks[1].term = Some(ret(1));
    f.blocks[2].insts = vec![literal(3, 0), bin(4, Bin::Div, 1, 3)];
    f.blocks[2].term = Some(ret(4));
    f.verify().unwrap();
    let mut short = Some(needed - 1);
    assert!(template(&f, &children, &mut short, false).is_none());
    assert_eq!(short, None);
    let outer = template(&f, &children, &mut Some(needed), false).unwrap();
    let g = finish(&f, outer).unwrap();
    assert_eq!(g.site, 4);
    compare(&g, |x, y| x.checked_mul(y).map(|_| x));
}
