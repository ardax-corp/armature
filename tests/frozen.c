// Freestanding so every Linux target can check the same snapshot without libm.
extern long long frozen_bias(void);
extern double frozen_scale(void);
extern _Bool frozen_enabled(void);
extern double frozen_atan(double);

int main(void) {
    if (frozen_bias() != -4294967313LL) return 1;
    if (frozen_scale() != -19.875) return 2;
    if (!frozen_enabled()) return 3;

    // Each row exercises a different argument reduction in Coil's math::atan.
    static const double cases[][2] = {
        {0.25, 0.24497866312686415},
        {0.5, 0.4636476090008061},
        {1.0, 0.7853981633974483},
        {1.5, 0.9827937232473291},
        {4.0, 1.3258176636680326},
        {__builtin_inf(), 1.5707963267948966},
    };
    for (int sign = -1; sign <= 1; sign += 2) {
        double zero = frozen_atan(sign * 0.0);
        if (zero != 0.0 || !!__builtin_signbit(zero) != (sign < 0)) return 4;
        for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
            double actual = frozen_atan(sign * cases[i][0]);
            double expected = sign * cases[i][1];
            if (!(__builtin_fabs(actual - expected) <= 0x1p-52)) return 5 + i;
        }
    }
    double nan = frozen_atan(__builtin_nan(""));
    return nan == nan ? 11 : 0;
}
