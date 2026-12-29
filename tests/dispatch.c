// Stand-in runtime dispatchers. Handles are deliberately unrelated to code
// addresses. Each dispatcher calls the selected compiled Coil definition.
#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long compose_word(long, long);
extern double choose_amount(long, long, long, double);
extern long bump(long);
extern double scale(double, long);
extern _Bool positive(long);

static long words, predicates, changes;
static const long handle = 0x1234567887654321L;

long apply_word(long token, long x) {
    ++words;
    if (token == handle) return bump(x);
    if (token == 9) return x - 1;
    return 10000;
}

_Bool test_word(long token, long x) {
    ++predicates;
    return token == 17 && positive(x);
}

double apply_amount(long token, double amount, long n) {
    ++changes;
    return token == 31 ? scale(amount, n) : -10000;
}

int check_dispatch(void) {
    for (long i = -10; i <= 10; ++i) {
        long a = compose_word(handle, i);
        double b = choose_amount(i, 17, 31, 2.5);
        if (a != 2 * i + 6 || b != (i > 0 ? 2.5 * i : 2.5)) return 1;
#ifndef CROSS_ENTRY
        printf("%ld\n%ld\n", a, (long)(b * 2));
#endif
    }
    if (words != 42 || predicates != 21 || changes != 10) return 2;
    return compose_word(9, 7) != 12 || words != 44;
}

#ifdef DISPATCH_MAIN
int main(void) {
    return check_dispatch();
}
#endif
