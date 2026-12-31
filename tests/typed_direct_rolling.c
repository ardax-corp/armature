#ifdef PRINT_ROLLING
#include <stdio.h>
#endif

typedef long long Word;
extern Word rolling(Word n);

static Word expected(Word n) {
    // The first call adds 7, then the previous iteration's index is used.
    return n > 0 ? 7 + (n - 1) * (n - 2) / 2 : 0;
}

int main(void) {
    // The low 32 bits alone would give a positive trip count.
    if (rolling(-4294967292LL) != 0) return 1;
    for (Word n = -10; n <= 20; ++n) {
        Word total = rolling(n);
        if (total != expected(n)) return 2;
#ifdef PRINT_ROLLING
        printf("%lld\n", total);
#endif
    }
    // Reuse both slots many times, exceed a 32-bit result and start over.
    if (rolling(100003) != expected(100003)) return 3;
    if (rolling(0) != 0 || rolling(1) != 7 || rolling(4) != 10) return 4;
    return 0;
}
