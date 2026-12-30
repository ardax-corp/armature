#include <stdint.h>
#include <math.h>

extern double copy_sign(double, double);
extern double scale_two(double, int64_t);
extern int64_t exponent(double);

int main(void) {
    const double values[] = {0.0, -0.0, -1.5, 0x1.000001p0, 0x1.000003p0,
                             0x1p-149, -0x1p-130, 0x1.fffffep127, INFINITY, NAN};
    for (unsigned i = 0; i < sizeof values / sizeof *values; ++i) {
        double x = values[i];
        for (int j = -1; j <= 1; ++j) {
            double sign = j == 0 ? -0.0 : (double)j;
            double want = copysignf((float)x, (float)sign);
            double got = copy_sign(x, sign);
            if (isnan(want) ? !isnan(got) : (got != want || signbit(got) != signbit(want))) return 1;
        }
        if (!isfinite(x) || !x) continue;
        if (exponent(x) != ilogbf((float)x)) return 2;
        for (int n = -7; n <= 7; ++n) {
            double want = ldexpf((float)x, n);
            if (scale_two(x, n) != want) return 3;
            if (scale_two(x, (INT64_C(1) << 32) + n) != want) return 4;
        }
    }
    return 0;
}
