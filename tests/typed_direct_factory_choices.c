#ifdef PRINT_CHOICES
#include <stdio.h>
#endif

typedef long long Word;
extern Word pick_op(_Bool flag, Word a, Word b, Word *out);
extern Word joined(_Bool flag, Word a, Word b, Word *out);
extern Word nested(Word a, Word b, Word c, Word *out);
extern Word configured(Word n, Word bias, Word *out);
extern Word preset(Word n, Word *out);
extern Word invoke_choice(Word handle, Word x);
extern Word run_choice(Word n);

static int check(Word n) {
    // Exact maximum record sizes with guards on both sides, including the
    // inherited 32-byte maximum for each forwarding factory.
    Word a[5] = {11, 0, 0, 0, 12};
    Word b[5] = {21, 0, 0, 0, 22};
    Word c[6] = {31, 0, 0, 0, 0, 32};
    Word d[6] = {41, 0, 0, 0, 0, 42};
    Word e[6] = {51, 0, 0, 0, 0, 52};
    Word bias = 0x34567890abcdefLL;
    Word f = pick_op(n > 0, n, 4, a + 1);
    Word g = joined(n > 0, n, 4, b + 1);
    Word h = nested(n, bias, -17, c + 1);
    Word i = configured(n, -bias, d + 1);
    Word j = preset(n, e + 1);
    if (f != (Word)(a + 1) || g != (Word)(b + 1) || h != (Word)(c + 1) ||
        i != (Word)(d + 1) || j != (Word)(e + 1)) return 1;

    Word pick = n > 0 ? 3 + n : 3 * n + 4;
    Word join = n > 0 ? 5 - n : 5 * n - 4;
    Word last = n < 0 ? 2 + n : n == 0 ? 7 : 2 * n + 4;
    if (run_choice(n) != pick + join + last) return 2;
    if (invoke_choice(f, 3) != pick || invoke_choice(g, 5) != join) return 3;
    if (invoke_choice(h, 9) != (n < 0 ? 9 + n : n == 0 ? bias : 9 * n + bias + 17)) return 4;
    if (invoke_choice(i, -6) != (n < 0 ? -6 + n : n == 0 ? -bias : -6 * n - bias - 3)) return 5;
    if (invoke_choice(j, 2) != last) return 6;
    if (a[0] != 11 || a[4] != 12 || b[0] != 21 || b[4] != 22 ||
        c[0] != 31 || c[5] != 32 || d[0] != 41 || d[5] != 42 ||
        e[0] != 51 || e[5] != 52) return 7;
    return 0;
}

int main(void) {
    for (Word n = -10; n <= 20; ++n) {
        int status = check(n);
        if (status) return status;
#ifdef PRINT_CHOICES
        printf("%lld\n", run_choice(n));
#endif
    }
    Word wide = 0x123456788765432LL;
    int status = check(wide);
    return status ? status : check(-wide);
}
