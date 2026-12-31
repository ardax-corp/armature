#include "typed_checked.h"
extern long long typed_series(long long, long long);
// The compiler stores float32 in an F64 word and rounds explicitly.
extern double typed_accumulate(double, double, double);
extern double typed_round(double, double);
extern _Bool typed_compare(long long, long long);
extern double typed_scale(long long, double);
extern _Bool typed_different(double, double);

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
    return 0;
}
