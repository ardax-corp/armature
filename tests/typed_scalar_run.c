// Freestanding C reference for the v1.1 scalar group.
#include "typed_scalars.h"
typedef unsigned I32;
typedef unsigned long long I64;
typedef _Bool BOOL;
typedef float F32;
typedef double F64;
#define DECL_U(name, tag, t, r) extern r name(t);
#define DECL_B(name, tag, t, r) extern r name(t, t);
SCALAR_CASES(DECL_U, DECL_B)

#define CHECK(expr) do { if (!(expr)) return __LINE__; } while (0)

// Work in unsigned words, entering signed division only for defined cases.
// The wider product fits at both operand widths.
#define CHECK_INTEGER(T, S, W, X, Y) do { \
    T a = (T)(X), b = (T)(Y); \
    S x = (S)a, y = (S)b; \
    unsigned n = sizeof(T) * 8, k = b & (n - 1), r = -k & (n - 1); \
    T min = (T)1 << (n - 1); \
    CHECK(band_##T(a,b) == (a & b)); \
    CHECK(bor_##T(a,b) == (a | b)); \
    CHECK(bxor_##T(a,b) == (a ^ b)); \
    CHECK(ne_##T(a,b) == (a != b)); \
    CHECK(ult_##T(a,b) == (a < b)); \
    CHECK(sle_##T(a,b) == (x <= y)); \
    CHECK(ule_##T(a,b) == (a <= b)); \
    CHECK(sgt_##T(a,b) == (x > y)); \
    CHECK(ugt_##T(a,b) == (a > b)); \
    CHECK(sge_##T(a,b) == (x >= y)); \
    CHECK(uge_##T(a,b) == (a >= b)); \
    CHECK(shl_##T(a,b) == (a << k)); \
    CHECK(lshr_##T(a,b) == (a >> k)); \
    CHECK(ashr_##T(a,b) == (T)(x >> k)); \
    CHECK(rotl_##T(a,b) == ((a << k) | (a >> r))); \
    CHECK(rotr_##T(a,b) == ((a >> k) | (a << r))); \
    CHECK(udiv_##T(a,b) == (b ? a / b : ~(T)0)); \
    CHECK(urem_##T(a,b) == (b ? a % b : a)); \
    int overflow = a == min && y == -1; \
    CHECK(sdiv_##T(a,b) == (!b ? ~(T)0 : overflow ? min : (T)(x / y))); \
    CHECK(srem_##T(a,b) == (!b ? a : overflow ? 0 : (T)(x % y))); \
    CHECK(smulh_##T(a,b) == (T)(((W)x * y) >> n)); \
    CHECK(umulh_##T(a,b) == (T)(((unsigned W)a * b) >> n)); \
    T swapped = 0; \
    for (unsigned j = 0; j < n; j += 8) swapped = (swapped << 8) | ((a >> j) & 255); \
    CHECK(swap_##T(a) == swapped); \
    unsigned leading = n, trailing = n, count = 0; \
    for (unsigned j = 0; j < n; ++j) { \
        if ((a >> j) & 1) { \
            if (!count) trailing = j; \
            leading = n - j - 1; \
            ++count; \
        } \
    } \
    CHECK(clz_##T(a) == leading); \
    CHECK(ctz_##T(a) == trailing); \
    CHECK(pop_##T(a) == count); \
    CHECK(nonzero_##T(a) == !!a); \
    CHECK(si_float_##T(a) == (float)x); \
    CHECK(ui_float_##T(a) == (float)a); \
    CHECK(si_double_##T(a) == (double)x); \
    CHECK(ui_double_##T(a) == (double)a); \
} while (0)

#define CHECK_FLOAT(T) do { \
    T nan = __builtin_nan(""), inf = __builtin_inf(); \
    CHECK(ne_##T(nan, nan) && !ne_##T(-0., 0.)); \
    CHECK(le_##T(-1, 0) && le_##T(0, 0) && !le_##T(nan, 1)); \
    CHECK(gt_##T(1, 0) && !gt_##T(0, 0) && !gt_##T(1, nan)); \
    CHECK(ge_##T(1, 0) && ge_##T(0, -0.) && !ge_##T(nan, 1)); \
    CHECK(ord_##T(inf, 0) && !ord_##T(0, nan)); \
    CHECK(uno_##T(nan, 1) && !uno_##T(inf, -inf)); \
    CHECK(neg_##T(3) == -3 && abs_##T(-3) == 3 && root_##T(9) == 3); \
    CHECK(i32_##T(inf) == 0x7fffffff && i32_##T(-inf) == 0x80000000); \
    CHECK(i32_##T(-3.75) == (I32)-3 && !i32_##T(nan)); \
    CHECK(u32_##T(inf) == ~0u && !u32_##T(-1) && !u32_##T(nan)); \
    CHECK(i64_##T(inf) == (~0ULL >> 1) && i64_##T(-inf) == (1ULL << 63)); \
    CHECK(i64_##T(-3.75) == (I64)-3 && !i64_##T(nan)); \
    CHECK(u64_##T(inf) == ~0ULL && !u64_##T(-1) && !u64_##T(nan)); \
} while (0)

int main(void) {
    static const I64 values[] = {
        0, 1, 2, 31, 32, 63, 64, 65, 0x7fffffff, 0x80000000, 0xffffffff,
        0x0123456789abcdefULL, 1ULL << 63, ~0ULL >> 1, ~0ULL - 2, ~0ULL
    };
    for (unsigned i = 0; i < sizeof(values) / sizeof(*values); ++i) {
        I64 v = values[i];
        CHECK(truncate_word(v) == (I32)v);
        CHECK(extend_u(v) == (I32)v);
        CHECK(extend_s(v) == (I64)(int)v);
        CHECK(float_bits(bits_float(v)) == (I32)v);
        CHECK(double_bits(bits_double(v)) == v);
        for (unsigned j = 0; j < sizeof(values) / sizeof(*values); ++j) {
            CHECK_INTEGER(I32, int, long long, v, values[j]);
            CHECK_INTEGER(I64, long long, __int128, v, values[j]);
        }
    }
    for (unsigned a = 0; a <= 1; ++a) {
        CHECK(invert(a) == !a && from_bool(a) == a);
        for (unsigned b = 0; b <= 1; ++b) {
            CHECK(band_bool(a,b) == (a & b) && bor_bool(a,b) == (a | b));
            CHECK(bxor_bool(a,b) == (a ^ b) && ne_bool(a,b) == (a != b));
        }
    }
    CHECK_FLOAT(F32);
    CHECK_FLOAT(F64);
    return 0;
}
