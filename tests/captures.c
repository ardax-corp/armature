#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long captured(long, double, _Bool, long);

int check_captures(void) {
    for (long n = -10; n <= 10; ++n) {
        long offset = n > 0 ? 2 : -2;
        long value = captured(n, 2.5, n > 0, 3);
        if (value != n * (n * 3 + offset) + offset) return 1;
#ifndef CROSS_ENTRY
        printf("%ld\n", value);
#endif
        // Vary every capture and the ordinary argument between calls.
        offset = n > 0 ? 7 : -7;
        if (captured(-n, -7.75, n <= 0, n) != -n * (-n * n + offset) + offset) return 2;
    }
    return 0;
}

#ifdef CAPTURES_MAIN
int main(void) {
    return check_captures();
}
#endif
