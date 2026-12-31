#include "typed_checked.h"
extern long long typed_two_powers(long long, long long, long long);
extern long long typed_series(long long, long long);
// The compiler stores float32 in an F64 word and rounds explicitly.
extern double typed_accumulate(double, double, double);
extern double typed_round(double, double);
extern _Bool typed_compare(long long, long long);
extern double typed_scale(long long, double);
extern _Bool typed_different(double, double);

extern long long typed_pick_int(_Bool, long long, long long);
extern double typed_pick_float(_Bool, double, double);
extern _Bool typed_pick_bool(_Bool, _Bool, _Bool);
extern long long typed_truncate(double);
extern long long typed_flag_word(_Bool);

typedef union { double value; unsigned long long bits; } FloatBits;

static double reference(double x, double y) {
    volatile float a = (float)x, b = (float)y;
    volatile float sum = (float)((double)a + (double)b);
    return (float)((double)sum - (double)a);
}

int main(void) {
    if (typed_round(16777216., 1.) != 0. || typed_round(16777216., 2.) != 2.) return 1;
    if (typed_accumulate(-1., 1., 1.) != 0.) return 2;
    if (typed_different(-0., 0.) || !typed_different(__builtin_nan(""), 0.)) return 3;
    if (!typed_compare(-9223372036854775807LL - 1, 9223372036854775807LL)) return 4;
    for (int i = -32; i <= 32; ++i) {
        double x = i * 0.1, y = 0.2 * (i + 1);
        double value = reference(x, y), expected = 0.;
        for (int j = 0; j < i; ++j) expected += value;
        if (typed_round(x, y) != value || typed_accumulate(i, x, y) != expected) return 5;
        if (typed_scale(i, 3.) != -(double)i / 3.) return 6;
        if (typed_compare(i, 0) != (i < 0)) return 7;
    }
    const long long min = -9223372036854775807LL - 1;
    if (typed_checked_add(min, 1) != min + 1 || typed_checked_sub(-1, 9223372036854775807LL) != min) return 8;
    if (typed_checked_mul(min / 2, 2) != min || typed_checked_neg(min + 1) != 9223372036854775807LL) return 9;
    if (typed_checked_div(-8, 3) != -2 || typed_checked_rem(-8, 3) != -2 || typed_checked_rem(min, -1)) return 10;
    if (typed_checked_left(1, 63) != min || typed_checked_right(min, 63) != -1) return 11;
    long long acc = -9;
    for (int i = 0; i < 32; ++i) {
        if (typed_series(-9, i) != acc) return 12;
        acc = acc * 3 + i;
    }
    for (int i = 0; i < 8; ++i) {
        _Bool c = i & 1, a = i & 2, b = i & 4;
        if (typed_flag_word(c) != c) return 19;
        if (typed_pick_bool(c, a, b) != !(c ? a : b)) return 13;
        if (typed_pick_int(c, min, -1) != (c ? 0 : 9223372036854775807LL)) return 14;
        FloatBits x = {.bits = 0x7ff8000012345678ULL}, y = {.bits = 1ULL << 63};
        FloatBits selected = {.value = typed_pick_float(c, x.value, y.value)};
        if (selected.bits != (c ? x.bits : y.bits)) return 15;
    }
    if (typed_truncate(__builtin_nan("")) || typed_truncate(-0.) ||
        typed_truncate(3.75) != 3 || typed_truncate(-3.75) != -3) return 16;
    if (typed_truncate(__builtin_inf()) != 9223372036854775807LL ||
        typed_truncate(-__builtin_inf()) != min || typed_truncate(-0x1p63) != min ||
        typed_truncate(0x1p63) != 9223372036854775807LL ||
        typed_truncate(0x1.fffffffffffffp62) != 9223372036854774784LL) return 17;
    for (int a = -3; a <= 7; ++a) {
        for (int b = -3; b <= 7; ++b) {
            long long expected = 0;
            for (int n = 0; n <= 10; ++n) {
                if (typed_checked_choices(n, a, b) != expected) return 18;
                int x = n < a ? n : b;
                int y = n < b ? a : x;
                expected += x ^ y;
            }
        }
    }
    if (typed_checked_power(0, 0) != 1 || typed_checked_power(min, 0) != 1 ||
        typed_checked_power(min, 1) != min || typed_checked_power(-2, 63) != min ||
        typed_checked_power(-1, 9223372036854775807LL) != -1) return 20;
    for (long long x = -8; x <= 8; ++x) {
        long long a = 1, b = 1;
        for (int n = 0; n <= 16; ++n) {
            if (typed_checked_power(x, n) != a || typed_two_powers(x, n, x + 1) != (a ^ b) + n) return 21;
            a *= x;
            b *= x + 1;
        }
    }
    return 0;
}
