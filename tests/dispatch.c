// Stand-in runtime dispatchers. Handles are deliberately unrelated to code
// addresses. Each dispatcher calls the selected compiled Coil definition.
#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

extern long compose_word(long, long);
extern double choose_amount(long, long, long, double);
extern long chain_word(long, long);
extern double relay_amount(long, long, long);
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
        long c = chain_word(handle, i);
        double d = relay_amount(31, i, 17);
        double b = choose_amount(i, 17, 31, 2.5);
        if (c != a + 2 || d != b) return 3;
        if (a != 2 * i + 6 || b != (i > 0 ? 2.5 * i : 2.5)) return 1;
#ifndef CROSS_ENTRY
        printf("%ld\n%ld\n%ld\n%ld\n", a, c, (long)(d * 2), (long)(b * 2));
#endif
    }
    if (words != 84 || predicates != 42 || changes != 20) return 2;
    return compose_word(9, 7) != 12 || chain_word(9, 7) != 14 || words != 88;
}

#ifdef DISPATCH_MAIN
int main(void) {
    return check_dispatch();
}
#endif
