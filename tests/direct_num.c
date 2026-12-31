// Operate on integer bit patterns so even INT64_MIN negation is defined.
typedef unsigned long long u64;
typedef union { u64 bits; double value; } f64;
typedef union { unsigned bits; float value; } f32;
extern u64 num_add(u64, u64);
extern u64 num_sub(u64, u64);
extern u64 num_mul(u64, u64);
extern u64 num_neg(u64);
extern _Bool num_fits(u64, u64);
extern u64 num_chain(u64, u64, u64);
extern double num_sqrt(double);
extern u64 num_bits(double);
extern double num_from_bits(u64);
extern double num_round(double);

// Check magnitudes against a quotient, independently of the high product.
static int fits(u64 a, u64 b) {
    const u64 limit = 0x7fffffffffffffffULL + ((a ^ b) >> 63);
    if (a >> 63) a = 0 - a;
    if (b >> 63) b = 0 - b;
    return !a || b <= limit / a;
}

#define LENGTH(a) (sizeof(a) / sizeof((a)[0]))
static int integers(void) {
    const u64 min = 1ULL << 63;
    const u64 values[] = {
        0, 1, -1ULL, 2, -2ULL, 3, -3ULL, min, min + 1, min - 1, min - 2,
        min / 2, min / 2 - 1, 0 - min / 2, 0 - min / 2 - 1,
        3037000499ULL, 3037000500ULL, -3037000499ULL, -3037000500ULL,
        0xffffffffULL, 0x100000000ULL, 0xfffffffedcba4321ULL
    };
    for (unsigned i = 0; i < LENGTH(values); ++i) {
        u64 a = values[i];
        if (num_neg(a) != 0 - a) return 1;
        for (unsigned j = 0; j < LENGTH(values); ++j) {
            u64 b = values[j];
            if (num_add(a, b) != a + b) return 2;
            if (num_sub(a, b) != a - b) return 3;
            if (num_mul(a, b) != a * b) return 4;
            if (num_fits(a, b) != fits(a, b)) return 5;
            for (unsigned k = 0; k < LENGTH(values); ++k) {
                u64 c = values[k], sum = a + b, delta = c - a;
                u64 product = sum * delta;
                u64 expected = fits(sum, delta) ? product + c : b - product;
                if (num_chain(a, b, c) != expected) return 6;
            }
        }
    }
    return 0;
}

static u64 bits(double d) {
    f64 v;
    v.value = d;
    return v.bits;
}

static int roots(void) {
    // Fixed binary64 answers avoid depending on a target math library.
    const u64 exact[][2] = {
        {0, 0}, {1ULL << 63, 1ULL << 63},
        {1, 0x1e60000000000000ULL},  // sqrt(2^-1074)
        {0x0010000000000000ULL, 0x2000000000000000ULL},
        {0x4000000000000000ULL, 0x3ff6a09e667f3bcdULL},  // sqrt(2)
        {0x4010000000000000ULL, 0x4000000000000000ULL},
        {0x7fefffffffffffffULL, 0x5fefffffffffffffULL},
        {0x7ff0000000000000ULL, 0x7ff0000000000000ULL}
    };
    for (unsigned i = 0; i < LENGTH(exact); ++i) {
        f64 input = {exact[i][0]};
        if (bits(num_sqrt(input.value)) != exact[i][1]) return 7;
    }
    const u64 invalid[] = {0xbff0000000000000ULL, 0x8000000000000001ULL,
                           0xfff0000000000000ULL, 0x7ff8000000000037ULL};
    for (unsigned i = 0; i < LENGTH(invalid); ++i) {
        f64 input = {invalid[i]};
        double result = num_sqrt(input.value);
        if (result == result) return 8;
    }
    return 0;
}

static int singles(void) {
    const unsigned samples[] = {0, 0x80000000U, 1, 0x80000001U, 0x007fffffU,
                                0x00800000U, 0xbeaaaaabU, 0x7f7fffffU,
                                0xff7fffffU, 0x7f800000U, 0xff800000U};
    for (unsigned i = 0; i < LENGTH(samples); ++i) {
        f32 sample = {samples[i]};
        double expected = sample.value;
        if (num_bits(expected) != sample.bits) return 9;
        if (bits(num_from_bits(0xdeadbeef00000000ULL | sample.bits)) != bits(expected)) return 10;
        if (bits(num_round(expected)) != bits(expected)) return 11;
    }
    // Halfway between consecutive binary32 values, rounding to even in both directions.
    if (num_bits(0x1.000001p0) != 0x3f800000U || num_bits(0x1.000003p0) != 0x3f800002U)
        return 12;
    if (num_round(16777217.) != 16777216. || num_round(16777219.) != 16777220.) return 13;
    double nan = num_from_bits(0x7fc00057U);
    if (nan == nan) return 14;
    u64 encoded = num_bits(nan);
    if (encoded >> 32 || (encoded & 0x7fffffffU) <= 0x7f800000U) return 15;
    return 0;
}

int main(void) {
    int err = integers();
    if (err) return err;
    err = roots();
    return err ? err : singles();
}
