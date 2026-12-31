#ifdef PRINT_COMBINE
#include <stdio.h>
#endif

typedef long long Word;
extern Word combine(Word n);
extern Word adder(Word k, Word *out);
extern Word adjust(double delta, _Bool add, Word *out);
extern Word invoke_factory(Word handle, Word x);

static int check(Word n, double delta) {
    // Two caller-owned records, including one tag per record and guards on both sides.
    Word a[4] = {11, 0, 0, 12};
    Word b[5] = {21, 0, 0, 0, 22};
    Word f = adder(n, &a[1]);
    Word g = adjust(delta, n > 0, &b[1]);
    if (f != (Word)&a[1] || g != (Word)&b[1]) return 1;
    Word offset = n > 0 ? (Word)delta : -(Word)delta;
    if (invoke_factory(f, invoke_factory(g, invoke_factory(f, 2))) != 2 + 2 * n + offset) return 2;
    if (combine(n) != 2 + 2 * n + (n > 0 ? 3 : -3)) return 3;
    if (invoke_factory(g, n) != n + offset || invoke_factory(f, -2) != n - 2) return 4;
    if (a[0] != 11 || a[3] != 12 || b[0] != 21 || b[4] != 22) return 5;
    return 0;
}

int main(void) {
    for (Word n = -10; n <= 20; ++n) {
        int status = check(n, -7.75);
        if (status) return status;
#ifdef PRINT_COMBINE
        printf("%lld\n", combine(n));
#endif
    }
    Word wide = 0x1234567887654321LL;
    int status = check(wide, 17592186044416.5);
    return status ? status : check(-wide, 17592186044416.5);
}
