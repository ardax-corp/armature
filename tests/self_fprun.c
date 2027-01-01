// Check the generated mixed-precision function against separate C operations.
extern double mixed_scale(double);

int main(void) {
    // Include ties and neighbours at the f64 to f32 conversion, cancellation,
    // and values beyond the precision of a single-precision significand.
    static const double inputs[] = {
        -0.0, 0.5, 1.0, -3.25, 1.5, 1.5 + 0x1p-24, 1.5 - 0x1p-25,
        1.5 + 0x1.01p-24, 1.5 - 0x1.01p-25, -16777217.0, 0x1.abcdep100,
        __builtin_inf(), -__builtin_inf(),
    };
    for (unsigned i = 0; i < sizeof inputs / sizeof *inputs; ++i) {
        volatile float narrow = (float)(inputs[i] - 0.5);
        // Force two rounding steps even on hosts that contract multiply-add.
        volatile float product = narrow * -1.5f;
        volatile float sum = product + 0.75f;
        if (mixed_scale(inputs[i]) != (double)sum / 3.0) return 1;
    }
    double nan = mixed_scale(__builtin_nan(""));
    if (nan == nan) return 2;
    return 0;
}
