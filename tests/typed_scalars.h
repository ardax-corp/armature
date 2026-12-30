// One list drives the input group and the consumer's C declarations.
// U and B receive (name, tag, parameter type, result type).
#define INTEGER_CASES(U, B, T) \
    B(band_##T, AND, T, T) \
    B(bor_##T, OR, T, T) \
    B(bxor_##T, XOR, T, T) \
    B(ne_##T, NE, T, I32) \
    B(ult_##T, ULT, T, I32) \
    B(sle_##T, SLE, T, I32) \
    B(ule_##T, ULE, T, I32) \
    B(sgt_##T, SGT, T, I32) \
    B(ugt_##T, UGT, T, I32) \
    B(sge_##T, SGE, T, I32) \
    B(uge_##T, UGE, T, I32) \
    B(shl_##T, SHL, T, T) \
    B(ashr_##T, ASHR, T, T) \
    B(lshr_##T, LSHR, T, T) \
    B(rotl_##T, ROTL, T, T) \
    B(rotr_##T, ROTR, T, T) \
    B(sdiv_##T, SDIV, T, T) \
    B(udiv_##T, UDIV, T, T) \
    B(srem_##T, SREM, T, T) \
    B(urem_##T, UREM, T, T) \
    B(smulh_##T, SMUL_HIGH, T, T) \
    B(umulh_##T, UMUL_HIGH, T, T) \
    U(swap_##T, BSWAP, T, T) \
    U(clz_##T, CLZ, T, T) \
    U(ctz_##T, CTZ, T, T) \
    U(pop_##T, POPCNT, T, T) \
    U(nonzero_##T, TO_BOOL, T, BOOL) \
    U(si_float_##T, SI_F32, T, F32) \
    U(ui_float_##T, UI_F32, T, F32) \
    U(si_double_##T, SI_F64, T, F64) \
    U(ui_double_##T, UI_F64, T, F64)

#define FLOAT_CASES(U, B, T) \
    B(ne_##T, FNE, T, BOOL) \
    B(le_##T, FLE, T, BOOL) \
    B(gt_##T, FGT, T, BOOL) \
    B(ge_##T, FGE, T, BOOL) \
    B(ord_##T, FORD, T, BOOL) \
    B(uno_##T, FUNO, T, BOOL) \
    U(neg_##T, FNEG, T, T) \
    U(abs_##T, FABS, T, T) \
    U(root_##T, SQRT, T, T) \
    U(i32_##T, SAT_I32, T, I32) \
    U(u32_##T, SAT_U32, T, I32) \
    U(i64_##T, SAT_I64, T, I64) \
    U(u64_##T, SAT_U64, T, I64)

#define SCALAR_CASES(U, B) \
    INTEGER_CASES(U, B, I32) \
    INTEGER_CASES(U, B, I64) \
    FLOAT_CASES(U, B, F32) \
    FLOAT_CASES(U, B, F64) \
    B(band_bool, AND, BOOL, BOOL) \
    B(bor_bool, OR, BOOL, BOOL) \
    B(bxor_bool, XOR, BOOL, BOOL) \
    B(ne_bool, NE, BOOL, I32) \
    U(invert, NOT, BOOL, BOOL) \
    U(from_bool, BOOL_I32, BOOL, I32) \
    U(truncate_word, TRUNC, I64, I32) \
    U(extend_s, SEXT, I32, I64) \
    U(extend_u, ZEXT, I32, I64) \
    U(bits_float, BITCAST, I32, F32) \
    U(float_bits, BITCAST, F32, I32) \
    U(bits_double, BITCAST, I64, F64) \
    U(double_bits, BITCAST, F64, I64)
