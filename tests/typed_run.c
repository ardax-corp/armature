extern float typed_choose(_Bool, float, float);
extern float typed_single(float, float);
extern float typed_wide(float, float);
extern float typed_loop(int, float);
extern unsigned typed_product(unsigned, unsigned);
extern int typed_less(long long, long long);
extern int typed_equal(_Bool, _Bool);
extern double typed_ratio(double, double);
extern _Bool typed_flt(float, float);
extern _Bool typed_feq(double, double);
extern long long typed_checked(_Bool, long long);

#ifdef TEST_TRAP
int main(void) {
    (void)typed_checked(0, 0);
    return 1;
}
#else
int main(void) {
    if (typed_choose(1, 16777216.0f, 1.0f) != 0.0f) return 1;
    if (typed_choose(0, 16777216.0f, 1.0f) != 1.0f) return 2;
    if (!typed_feq(-0.0, 0.0) || typed_flt(-0.0f, 0.0f)) return 9;
    if (typed_feq(__builtin_nan(""), 0.0) || typed_flt(__builtin_nanf(""), 1.0f)) return 10;
    for (int i = -64; i <= 64; ++i) {
        float a = i * 0.125f, b = i * 0.2f;
        volatile float sum = a + b;
        volatile double wide = (double)a + b;
        if (typed_single(a, b) != sum - a) return 3;
        if (typed_wide(a, b) != (float)(wide - a)) return 4;
        if (typed_choose(1, a, b) != typed_single(a, b)) return 5;
        if (typed_choose(0, a, b) != typed_wide(a, b)) return 6;
        if (typed_checked(1, i) != i + 1) return 7;
        volatile float expected = 1.0f;
        for (int j = 0; j < i + 64; ++j) expected += b;
        if (typed_loop(i + 64, b) != expected) return 8;
        unsigned x = 0x80000000u + i, y = 33u - i;
        if (typed_product(x, y) != x * y) return 11;
        if (typed_less(i, -i) != (i < -i)) return 12;
        if (typed_equal(i & 1, i & 2) != (!!(i & 1) == !!(i & 2))) return 13;
        if (typed_ratio(a, i + 65) != (2.0 * a) / (i + 65)) return 14;
        if (typed_flt(a, b) != (a < b) || typed_feq(a, b) != (a == b)) return 15;
    }
    return 0;
}
#endif
