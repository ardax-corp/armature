// Distinct, noncommutative test doubles for targets without a math sysroot.
// The native test in math_ops.c checks the real library including NaNs.
extern double power_of(double, double);
extern double remainder_of(double, double);
extern double power_mod(double, double, double);

double pow(double a, double b) { return a * 4.0 - b; }
double fmod(double a, double b) { return b * 2.0 + a; }

int main(void) {
    if (power_of(-2.0, 3.0) != -11.0) return 1;
    if (remainder_of(-2.0, 3.0) != 4.0) return 2;
    if (power_mod(-2.0, 3.0, 0.25) != -10.5) return 3;
    return 0;
}
