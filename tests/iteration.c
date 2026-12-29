#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long repeated(long);

int check_iteration(void) {
    for (long n = -2; n <= 20; ++n) {
        long value = repeated(n);
        long expected = n <= 0 ? 0 : n * (n - 1) / 2 - (n > 2 ? 2 : 0);
        if (value != expected) return 1;
#ifndef CROSS_ENTRY
        printf("%ld\n", value);
#endif
    }
    return repeated(10000) == 49994998 ? 0 : 2;
}

#ifdef ITERATION_MAIN
int main(void) {
    return check_iteration();
}
#endif
