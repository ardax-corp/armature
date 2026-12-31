// Handles select implementations, never code addresses. All three tokens
// share their low word to catch narrowing or reordering during forwarding.
typedef long long Word;
#define BUMP 0x1234567887654321LL
#define TEST 0x2222222287654321LL
#define SCALE 0x3333333387654321LL

extern Word compose_word(Word, Word);
extern Word relay_word(Word, Word);
extern Word chain_word(Word, Word);
extern double choose_amount(Word, Word, Word, double);
extern double relay_amount(Word, Word, Word);
extern Word bump(Word);
extern _Bool positive(Word);
extern double scale(double, Word);

static unsigned words, tests, changes, bad;

Word apply_word(Word handle, Word x) {
    ++words;
    if (handle == BUMP) return bump(x);
    if (handle == -7) return 2 * x - 1;
    ++bad;
    return 0;
}

_Bool test_word(Word handle, Word n) {
    ++tests;
    if (handle != TEST) ++bad;
    return positive(n);
}

double apply_amount(Word handle, double x, Word n) {
    ++changes;
    if (handle != SCALE) ++bad;
    return scale(x, n);
}

int main(void) {
    for (Word n = -10; n <= 10; ++n) {
        if (compose_word(BUMP, n) != 2 * n + 6) return 1;
        if (relay_word(n, BUMP) != 2 * n + 8) return 2;
        if (chain_word(BUMP, n) != 2 * n + 8) return 3;
        if (chain_word(-7, n) != 5 * n - 1) return 4;
        if (choose_amount(n, TEST, SCALE, -1.25) != (n > 0 ? -1.25 * n : -1.25)) return 5;
        if (relay_amount(SCALE, n, TEST) != (n > 0 ? 2.5 * n : 2.5)) return 6;
    }
    if (bad || words != 168 || tests != 42 || changes != 20) return 7;
    // Integer inputs and results must also retain the high word.
    Word wide = 0x100000000000001LL;
    if (chain_word(BUMP, wide) != 2 * wide + 8 || words != 170 || bad) return 8;
    return 0;
}
