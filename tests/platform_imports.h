// Functions imported by the native MIR and text drivers, respectively.
extern double weighted_total(long long, double);
extern long long series(long long, long long);

extern word exchange64(unsigned char *, word);
extern long long move_range(unsigned char *, const unsigned char *, long long);

static int check_imports(unsigned long long input) {
    // A word-aligned base makes both addresses deliberately unaligned.
    word buffer[2] = {0, 0};
    unsigned char *p = (unsigned char *)buffer;
    p[0] = 123;
    p[12] = 97;
    word value = input ^ 0x0123456789abcdefULL;
    if (exchange64(p + 1, value) != 0) return 0;
    if (move_range(p + 4, p + 1, 8) != 8) return 0;
    if (exchange64(p + 4, 0) != value || p[0] != 123 || p[12] != 97) return 0;
    long long n = (long long)(input & 255) - 128;
    double amount = 0.25 * n;
    double wanted = n > 0 ? amount + (n + 17) : amount;
    // The integer loop multiplies by three and adds the iteration number.
    return weighted_total(n, amount) == wanted && series(n, 3) == 27 * n + 5;
}
