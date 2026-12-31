//! Pure Coil numeric hosts that have direct, allocation-free typed forms.
//! Keep the wire expansion target independent. The final instruction in each
//! sequence supplies the result ID used by subsequent MIR instructions.
use super::{BITCAST, CONST, DEMOTE, PROMOTE, TO_BOOL, ZEXT};
use compiler::native_mir::{MirFunc, MirInst, MirTy, ValueId};
use common::{
    FFI_F32_BITS_ID, FFI_F32_FROM_BITS_ID, NUM_MUL_FITS_ID, NUM_SQRT_ID, NUM_WRAPPING_ADD_ID,
    NUM_WRAPPING_MUL_ID, NUM_WRAPPING_NEG_ID, NUM_WRAPPING_SUB_ID,
};

const ADD: i64 = 20;
const SUB: i64 = 21;
const MUL: i64 = 22;
const EQ: i64 = 23;
const ASHR: i64 = 37;
const SMUL_HIGH: i64 = 45;
const SQRT: i64 = 67;
const TRUNC: i64 = 68;
const I64_TAG: i64 = 3;

pub(super) enum Operation {
    Add(ValueId, ValueId),
    Sub(ValueId, ValueId),
    Mul(ValueId, ValueId),
    Neg(ValueId),
    Fits(ValueId, ValueId),
    Sqrt(ValueId),
    Bits(ValueId),
    FromBits(ValueId),
}

// Leaf safety, arithmetic prediction and ordinary emission must agree on
// both the host identity and its complete scalar signature.
pub(super) fn decode(f: &MirFunc, inst: &MirInst) -> Result<Option<Operation>, String> {
    use MirTy::{Bool, F64, I64};
    use Operation::*;
    let MirInst::HostInvoke { native_id, dest, dest_hi, layout, args } = inst else {
        return Ok(None);
    };
    let invalid = || format!("invalid numeric signature for host {native_id} at {dest}");
    let (op, input, result) = match (*native_id, args.as_slice()) {
        (NUM_SQRT_ID, &[x]) => (Sqrt(x), F64, F64),
        (NUM_WRAPPING_ADD_ID, &[x, y]) => (Add(x, y), I64, I64),
        (NUM_WRAPPING_SUB_ID, &[x, y]) => (Sub(x, y), I64, I64),
        (NUM_WRAPPING_MUL_ID, &[x, y]) => (Mul(x, y), I64, I64),
        (NUM_WRAPPING_NEG_ID, &[x]) => (Neg(x), I64, I64),
        (NUM_MUL_FITS_ID, &[x, y]) => (Fits(x, y), I64, Bool),
        (FFI_F32_BITS_ID, &[x]) => (Bits(x), F64, I64),
        (FFI_F32_FROM_BITS_ID, &[x]) => (FromBits(x), I64, F64),
        (NUM_SQRT_ID | NUM_WRAPPING_ADD_ID | NUM_WRAPPING_SUB_ID | NUM_WRAPPING_MUL_ID
            | NUM_WRAPPING_NEG_ID | NUM_MUL_FITS_ID | FFI_F32_BITS_ID | FFI_F32_FROM_BITS_ID, _) =>
            return Err(invalid()),
        _ => return Ok(None),
    };
    if dest_hi.is_some() || *layout != 0 || f.ty(*dest) != result
        || args.iter().any(|&v| f.ty(v) != input)
    {
        return Err(invalid());
    }
    Ok(Some(op))
}

pub(super) fn emit(
    f: &MirFunc,
    inst: &MirInst,
    id: impl Fn(&ValueId) -> Result<i64, String>,
    out: &mut Vec<i64>,
    next: &mut i64,
) -> Result<bool, String> {
    use Operation::*;
    let Some(op) = decode(f, inst)? else { return Ok(false) };
    let base = *next;
    let mut push = |words: &[i64]| {
        out.extend_from_slice(words);
        *next += 1;
    };
    match op {
        Sqrt(x) => push(&[SQRT, id(&x)?]),
        Add(x, y) => push(&[ADD, id(&x)?, id(&y)?]),
        Sub(x, y) => push(&[SUB, id(&x)?, id(&y)?]),
        Mul(x, y) => push(&[MUL, id(&x)?, id(&y)?]),
        Neg(x) => {
            let x = id(&x)?;
            push(&[CONST, I64_TAG, 0]);
            push(&[SUB, base, x]);
        }
        Fits(x, y) => {
            // A signed product fits if the high half is the sign extension
            // of the low half. Neither multiply can trap.
            let (x, y) = (id(&x)?, id(&y)?);
            push(&[MUL, x, y]);
            push(&[SMUL_HIGH, x, y]);
            push(&[CONST, I64_TAG, 63]);
            push(&[ASHR, base, base + 2]);
            push(&[EQ, base + 1, base + 3]);
            push(&[TO_BOOL, base + 4]);
        }
        Bits(x) => {
            push(&[DEMOTE, id(&x)?]);
            push(&[BITCAST, base]);
            push(&[ZEXT, base + 1]);
        }
        FromBits(x) => {
            push(&[TRUNC, id(&x)?]);
            push(&[BITCAST, base]);
            push(&[PROMOTE, base + 1]);
        }
    }
    Ok(true)
}

#[cfg(test)]
mod tests {
    use super::*;
    use compiler::native_mir::MirTy::{Bool, F64, I64};

    #[test]
    fn reject_wrong_types_arity_and_multiword_shapes_before_emitting() {
        for (host, arity, arg, ret) in [
            (NUM_SQRT_ID, 1, F64, F64),
            (NUM_WRAPPING_ADD_ID, 2, I64, I64),
            (NUM_WRAPPING_SUB_ID, 2, I64, I64),
            (NUM_WRAPPING_MUL_ID, 2, I64, I64),
            (NUM_WRAPPING_NEG_ID, 1, I64, I64),
            (NUM_MUL_FITS_ID, 2, I64, Bool),
            (FFI_F32_BITS_ID, 1, F64, I64),
            (FFI_F32_FROM_BITS_ID, 1, I64, F64),
        ] {
            let mut f = MirFunc::new("numeric");
            f.types = vec![arg, arg, ret, I64];
            let reject = |f: &MirFunc, count, layout, dest_hi| {
                let inst = MirInst::HostInvoke {
                    native_id: host,
                    args: (0..count).map(ValueId).collect(),
                    dest: ValueId(2),
                    dest_hi,
                    layout,
                };
                let mut words = Vec::new();
                let mut next = 2;
                let result = emit(f, &inst, |v| Ok(v.0 as i64), &mut words, &mut next);
                assert!(result.unwrap_err().contains("invalid numeric signature"));
                assert!(words.is_empty());
                assert_eq!(next, 2);
            };
            reject(&f, arity - 1, 0, None);
            reject(&f, arity + 1, 0, None);
            reject(&f, arity, 4, None);
            reject(&f, arity, 0, Some(ValueId(3)));
            for i in [0, arity as usize - 1, 2] {
                let old = f.types[i];
                f.types[i] = if old == I64 { F64 } else { I64 };
                reject(&f, arity, 0, None);
                f.types[i] = old;
            }
        }
    }
}
