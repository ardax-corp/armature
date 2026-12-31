// Freestanding C oracle, including signed and unsigned boundaries and wrapped I32 addition.
typedef unsigned long long Word;
extern Word switch_extremes(long long, Word, Word);
extern double switch_sparse(int, double, double, double);
extern unsigned switch_u32(unsigned, unsigned, unsigned);
extern Word switch_u64(Word, Word, Word);

static Word expected_unsigned(Word key, Word top, Word middle) {
    if (key <= 1) return 17 - 31ULL;
    if (key >= top - 1) return 31 - 17;
    if (key >= middle - 1 && key <= middle + 1) return key - 17;
    if (key == middle + 2) return 31 - key;
    return 0;
}

static int check(long long key) {
    const Word a = 0x123456789abcdef0ULL, b = 0xfedcba9876543210ULL;
    const long long last = 9223372036854775807LL;
    Word expected = ((Word)key ^ a) - b;
    if (key <= -last || (key >= -1 && key <= 1)) expected = a - b;
    if (key >= last - 1) expected = b - a;
    if (key == 2) expected = 0;
    return switch_extremes(key, a, b) == expected;
}

int main(void) {
    const long long last = 9223372036854775807LL;
    for (int i = 0; i < 5; ++i)
        if (!check(last - i) || !check(-last - 1 + i)) return 1;
    for (int i = -2100; i <= 2100; ++i) {
        if (!check(i)) return 2;
        int n = i + 1;
        double expected = -0.5;
        if (n >= -2048 && n <= -2044) expected = -3.75;
        if (n >= -63 * 31 && n <= 63 * 31 && n % 31 == 0)
            expected = (63 - n / 31) & 1 ? 2.25 : -3.75;
        if (switch_sparse(i, -3.75, 2.25, -0.5) != expected) return 3;
    }
    if (switch_sparse(2147483647, 0, 1, 2) != 2) return 4;
    for (unsigned i = 0; i < 16; ++i) {
        for (unsigned j = 0; j < 2; ++j) {
            unsigned k = (j << 31) + i - 8;
            Word n = ((Word)j << 63) + i - 8;
            if (switch_u32(k, 17, 31) != (unsigned)expected_unsigned(k, ~0U, 1U << 31)) return 5;
            if (switch_u64(n, 17, 31) != expected_unsigned(n, ~0ULL, 1ULL << 63)) return 6;
        }
    }
    return 0;
}
