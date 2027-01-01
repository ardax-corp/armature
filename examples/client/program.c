// Link the objects of either client and check them through the C ABI.
#include <stdint.h>

double scale_add(double x, double y, double z);
int64_t gcd(int64_t a, int64_t b);
int64_t sum_of_squares(int64_t x, int64_t y);
int64_t square(int64_t x);
int64_t apply(int64_t x);

static int calls;
int64_t host_hook(int64_t x) {
    calls += 1;
    return x + 1;
}

int main(void) {
    if (scale_add(1.5, -4.0, 0.25) != -5.75) return 1;
    if (gcd(1071, 462) != 21 || gcd(0, 5) != 5 || gcd(-9, 6) * gcd(-9, 6) != 9) return 2;
    if (sum_of_squares(3, -4) != 25 || square(-7) != 49) return 3;
    if (apply(6) != 37 || calls != 1) return 4;
    return 0;
}
