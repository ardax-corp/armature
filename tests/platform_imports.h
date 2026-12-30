// Functions imported by the native MIR and text drivers, respectively.
extern double weighted_total(long long, double);
extern long long series(long long, long long);

static int check_imports(unsigned long long input) {
    long long n = (long long)(input & 255) - 128;
    double amount = 0.25 * n;
    double wanted = n > 0 ? amount + (n + 17) : amount;
    // The integer loop multiplies by three and adds the iteration number.
    return weighted_total(n, amount) == wanted && series(n, 3) == 27 * n + 5;
}
