#include <assert.h>
#include <math.h>
#include <stddef.h>

extern double power_of(double, double);
extern double remainder_of(double, double);
extern double power_mod(double, double, double);

static void same(double actual, double expected) {
    if (isnan(expected)) {
        assert(isnan(actual));
    } else {
        assert(actual == expected && !!signbit(actual) == !!signbit(expected));
    }
}

int main(void) {
    const double values[] = {-INFINITY, -13.5, -3, -2, -1, -0.0, 0.0, 0.5,
                             1, 2, 3, 5, 0x1p-1022, 0x1p1023, INFINITY, NAN};
    size_t n = sizeof values / sizeof values[0];
    for (size_t i = 0; i < n; ++i) {
        for (size_t j = 0; j < n; ++j) {
            double a = values[i], b = values[j], c = values[(i + j) % n];
            same(power_of(a, b), pow(a, b));
            same(remainder_of(a, b), fmod(a, b));
            same(power_mod(a, b, c), fmod(pow(a, b), c));
        }
    }
}
