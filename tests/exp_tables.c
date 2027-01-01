// Exercise Coil's own math::exp and a separate indexed I64 constant.
extern long long frozen_lookup(long long i);
extern double frozen_exp(double x);

typedef union { unsigned long long bits; double value; } Word;

#ifdef FREESTANDING
// The only libm dependency of math::exp is pow2 with a normal result.
double pow(double base, double exponent) {
    if (base != 2.0 || !(exponent >= -1022 && exponent <= 1023) ||
        (int)exponent != exponent) return __builtin_nan("");
    return (Word){.bits = (unsigned long long)(1023 + (int)exponent) << 52}.value;
}
#else
#include <math.h>
#endif

// Positive binary64 results have monotonically ordered bit patterns.
static int near_exp(double x, double expected) {
    Word a = {.value = frozen_exp(x)}, b = {.value = expected};
    if (!(a.value > 0 && a.value < __builtin_inf())) return 0;
    return (a.bits > b.bits ? a.bits - b.bits : b.bits - a.bits) <= 2;
}

int main(void) {
    static const long long offsets[] = {17, -4294967313LL, 0, 8589934601LL};
    for (int i = 0; i < 4; ++i) {
        if (frozen_lookup(i) != offsets[i]) return i + 1;
    }
    if (frozen_exp(-0.0) != 1.0 || frozen_exp(0.0) != 1.0) return 5;
    if (frozen_exp(-746.0) != 0.0 || frozen_exp(-__builtin_inf()) != 0.0) return 6;
    if (frozen_exp(710.0) != __builtin_inf() ||
        frozen_exp(__builtin_inf()) != __builtin_inf()) return 7;
    double nan = frozen_exp(__builtin_nan(""));
    if (nan == nan) return 8;

    // Both sides of the large-argument branches, including subnormal output.
    static const double cases[][2] = {
        {-745, 0x1p-1074}, {-710, 0x0.33802fd28b3c3p-1022},
        {-512, 0x1.44109edb20931p-739}, {-511, 0x1.b8732c7342422p-738},
        {-1, 0x1.78b56362cef38p-2}, {-0.125, 0x1.c3d6a24ed8222p-1},
        {0.125, 0x1.2216045b6f5cdp+0}, {0.6875, 0x1.fd1de6182f8c9p+0},
        {1, 0x1.5bf0a8b145769p+1}, {3, 0x1.415e5bf6fb106p+4},
        {511, 0x1.29962d4de103dp+737}, {512, 0x1.9476504ba852ep+738},
        {709, 0x1.d422d2be5dc9bp+1022},
    };
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        if (!near_exp(cases[i][0], cases[i][1])) return 9 + i;
    }
#ifndef FREESTANDING
    // Visit every table index with a nonzero reduction remainder.
    for (int i = -2048; i < 2048; ++i) {
        double x = (i + 0.375) * 0x1.62e42fefa39efp-8;
        if (!near_exp(x, exp(x))) return 22;
    }
    for (int i = -710 * 16; i <= 709 * 16; ++i) {
        double x = i / 16.0;
        if (!near_exp(x, exp(x))) return 23;
    }
#endif
    return 0;
}
