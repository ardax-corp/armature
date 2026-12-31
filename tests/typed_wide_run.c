// Fixed 64-bit words also exercise internal I128 operations on Win64.
typedef unsigned long long Word;
extern Word wide_madd(Word, Word, Word);
extern Word wide_extend(int, Word);
extern void wide_rotate(Word *, const Word *, Word);
extern void wide_high(Word *, const Word *, const Word *);
extern void wide_divmod(Word *, const Word *, const Word *);

int main(void) {
    // High word of (hi:lo) * n + (1:~0).
    if (wide_madd(0, 0, 1) != 1 || wide_madd(1, 0, 1) != 2) return 1;
    if (wide_madd(~0ULL, 2, 3) != 10) return 2;
    if (wide_extend(-2, 0) != ~0ULL || wide_extend(-1, 0) != 0 ||
        wide_extend(0, ~0ULL) != 1) return 3;

    _Alignas(16) Word x[2] = {1, 2}, y[2] = {3, 0}, out[6];
    wide_rotate(x, x, 193);
    if (x[0] != 4 || x[1] != 2) return 4;
    x[0] = 0;
    x[1] = 1ULL << 63;
    wide_divmod(out, x, y);
    if (out[0] != 0xaaaaaaaaaaaaaaaaULL || out[1] != 0x2aaaaaaaaaaaaaaaULL ||
        out[2] != 2 || out[3] != 0) return 5;
    y[0] = 0;
    wide_divmod(out, x, y);
    if (out[0] != ~0ULL || out[1] != ~0ULL || out[2] != 0 || out[3] != x[1]) return 6;
    y[0] = 1;
    y[1] = 1;
    wide_divmod(out, x, y);
    if (out[0] != (1ULL << 63) - 1 || out[1] || out[2] != (1ULL << 63) + 1 || out[3])
        return 7;
    // (2^65 - 1)^2 carries twice out of the second word.
    x[0] = ~0ULL;
    x[1] = 1;
    wide_high(out, x, x);
    if (out[0] != 1 || out[1] != ~3ULL || out[2] != 3 || out[3] ||
        out[4] != 3 || out[5]) return 8;
    // With both inputs all ones, the signed product is exactly one.
    x[0] = x[1] = ~0ULL;
    wide_high(out, x, x);
    if (out[0] != 1 || out[1] || out[2] != ~1ULL || out[3] != ~0ULL ||
        out[4] || out[5]) return 9;
    wide_high(out, x, y);
    if (out[0] != ~0ULL || out[1] != ~1ULL || out[2] || out[3] != 1 ||
        out[4] != ~0ULL || out[5] != ~0ULL) return 10;
    return 0;
}
