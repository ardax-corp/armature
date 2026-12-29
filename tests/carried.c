#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long run_carried(long n, long seed);
extern long run_lag(long n, long seed);

int check_carried(void) {
    for (long test = -2; test <= 21; ++test) {
        long n = test == 21 ? 10000 : test;
        long first = run_carried(n, 7);
        long second = run_lag(n, 7);
        long a = 0, b = 0;
        for (long i = 0; i < n; ++i) {
            a += i == 0 ? 7 : i - 1;
            b += i < 2 ? 7 : i - 2 + n;
        }
        if (a != first) return 1;
        if (b != second) return 2;
#ifndef CROSS_ENTRY
        if (n <= 20) printf("%ld\n%ld\n", first, second);
#endif
    }
    return 0;
}

#ifdef CARRIED_MAIN
int main(void) {
    return check_carried();
}
#endif
