// No runtime is needed. Each generated caller supplies a captured seed to
// the loop and the loop constructs a new environment before each use.
typedef long long Word;
extern Word run_carried(Word n, Word seed);
extern Word run_lag(Word n, Word seed);

#ifndef LAG
#define LAG 2
#endif

static int check(Word n, Word seed) {
    // After the initial callback(s), the captured indices start at zero.
    Word one = n > 0 ? seed + (n - 1) * (n - 2) / 2 : 0;
    Word rest = n > LAG ? n - LAG : 0;
    Word delayed = n <= 0 ? 0 : (n - rest) * seed + rest * n + rest * (rest - 1) / 2;
    return run_carried(n, seed) == one && run_lag(n, seed) == delayed;
}

int main(void) {
    // Negative count with a positive low word. Do not truncate it to I32.
    if (!check(-4294967292LL, 7)) return 1;
    for (Word n = -2; n <= 64; ++n) {
        if (!check(n, 0x1234567887654321LL + n)) return 2;
        if (!check(n, -0x1234567887654321LL - n)) return 3;
        if (!check(n, 0)) return 4;
    }
    // Reuse each environment many times and exceed 32-bit totals.
    if (!check(100003, -71)) return 5;
    if (!check(3, 19) || !check(2, -31)) return 6;
    return 0;
}
