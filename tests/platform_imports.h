// Functions imported by the native MIR and text drivers, respectively.
extern double weighted_total(long long, double);
extern long long series(long long, long long);

extern word exchange64(unsigned char *, word);
extern long long move_range(unsigned char *, const unsigned char *, long long);

extern word compare_word(word *, word, word);
extern word increment_word(word *, word);
extern word publish_word(word *, word);

#define main check_pairs
#include "pairs.c"
#undef main

static int check_imports(unsigned long long input) {
    if (check_pairs() != 0) return 0;
    // A word-aligned base makes both addresses deliberately unaligned.
    word buffer[2] = {0, 0};
    unsigned char *p = (unsigned char *)buffer;
    p[0] = 123;
    p[12] = 97;
    word value = input ^ 0x0123456789abcdefULL;
    if (exchange64(p + 1, value) != 0) return 0;
    if (move_range(p + 4, p + 1, 8) != 8) return 0;
    if (exchange64(p + 4, 0) != value || p[0] != 123 || p[12] != 97) return 0;
    word shared = 0;
    if (publish_word(&shared, value) != 1 || shared != value) return 0;
    if (compare_word(&shared, ~value, 1) != value || shared != value) return 0;
    if (compare_word(&shared, value, ~0ULL) != value || shared != ~0ULL) return 0;
    if (increment_word(&shared, 1) != ~0ULL || shared != 0) return 0;
    long long n = (long long)(input & 255) - 128;
    double amount = 0.25 * n;
    double wanted = n > 0 ? amount + (n + 17) : amount;
    // The integer loop multiplies by three and adds the iteration number.
    return weighted_total(n, amount) == wanted && series(n, 3) == 27 * n + 5;
}
