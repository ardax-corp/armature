#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long combine(long n);
extern long rolling(long n);
extern long pick_op(_Bool flag, long a, long b, long *out);
extern long joined(_Bool flag, long a, long b, long *out);
extern long nested(long a, long b, long c, long *out);
extern long preset(long n, long *out);
extern long invoke_pick(long handle, long x);
extern long run_choice(long n);
extern long adder(long k, long *out);
extern long adjust(double delta, _Bool add, long *out);
extern long invoke_add(long handle, long x);

int check_factory(void) {
    // Includes the tag for the shared dispatcher. Check both boundaries.
    long a[4] = {11, 0, 0, 12};
    long b[5] = {21, 0, 0, 0, 22};
    long f = adder(7, &a[1]);
    long g = adjust(4.75, 0, &b[1]);
    if (f != (long)&a[1] || g != (long)&b[1]) return 1;
    if (invoke_add(f, invoke_add(g, 2)) != 5) return 2;
    if (a[0] != 11 || a[3] != 12 || b[0] != 21 || b[4] != 22) return 3;
    for (long n = -10; n <= 20; ++n) {
        long h = pick_op(n > 0, n, 4, &b[1]);
        long choice = run_choice(n);
        if (h != (long)&b[1] || b[0] != 21 || b[4] != 22) return 7;
        long c[5] = {31, 0, 0, 0, 32};
        long j = joined(n > 0, n, 4, &c[1]);
        if (j != (long)&c[1] || c[0] != 31 || c[4] != 32) return 8;
        if (invoke_pick(h, 3) != (n > 0 ? 3 + n : 3 * n + 4)) return 9;
        if (invoke_pick(j, 5) != (n > 0 ? 5 - n : 5 * n - 4)) return 10;
        long d[6] = {41, 0, 0, 0, 0, 42};
        long k = nested(n, 7, 2, &d[1]);
        long expected = n < 0 ? 2 + n : n == 0 ? 7 : 2 * n + 5;
        if (k != (long)&d[1] || d[0] != 41 || d[5] != 42) return 11;
        if (invoke_pick(k, 2) != expected) return 12;
        long via_wrapper = n > 0 ? expected - 1 : expected;
        if (choice != (n > 0 ? 8 : 8 * n) + via_wrapper) return 13;
        long e[6] = {51, 0, 0, 0, 0, 52};
        long wrapped = preset(n, &e[1]);
        if (wrapped != (long)&e[1] || e[0] != 51 || e[5] != 52) return 14;
        if (invoke_pick(wrapped, 2) != via_wrapper) return 15;
        long value = combine(n);
        long total = rolling(n);
        if (value != 2 + n * 2 + (n > 0 ? 3 : -3)) return 4;
        if (total != (n > 0 ? 7 + (n - 1) * (n - 2) / 2 : 0)) return 5;
#ifndef CROSS_ENTRY
        printf("%ld\n%ld\n%ld\n", value, total, choice);
#endif
    }
    return rolling(10000) == 49985008 ? 0 : 6;
}

#ifdef FACTORY_MAIN
int main(void) {
    return check_factory();
}
#endif
