// Freestanding caller. The expected bytes come from the original indices,
// so the oracle is independent of the copy direction.
typedef unsigned char Byte;
typedef unsigned long long Word;
extern Word typed_move(Byte *, const Byte *, long long);
extern Word typed_move_fixed(Byte *, const Byte *);
extern Word typed_move_live(Byte *, const Byte *, long long, Word);
extern double typed_move_chain(Byte *, Byte *, const Byte *, long long, double, double);

static Byte pattern(unsigned i) {
    return (Byte)(i * 197 + 41);
}

static int check(unsigned dst, unsigned src, unsigned count) {
    Byte buf[192];
    // Every seven-byte case also runs through the constant-count lowering.
    int variants = count == 7 ? 2 : 1;
    for (int fixed = 0; fixed < variants; ++fixed) {
        for (unsigned i = 0; i < sizeof(buf); ++i) buf[i] = pattern(i);
        Word result = fixed ? typed_move_fixed(buf + dst, buf + src)
                            : typed_move(buf + dst, buf + src, count);
        if (result != 0) return 1;
        for (unsigned i = 0; i < sizeof(buf); ++i) {
            unsigned original = i >= dst && i < dst + count ? src + (i - dst) : i;
            if (buf[i] != pattern(original)) return 2;
        }
    }
    return 0;
}

int main(void) {
    if (typed_move_fixed(0, 0) || typed_move(0, 0, 7)) return 12;
    if (typed_move(0, 0, 0) || typed_move(0, 0, -1)) return 3;
    Byte buf[96];
    if (typed_move(buf, 0, -1) || typed_move(0, buf, -9223372036854775807LL - 1) ||
        typed_move(0, buf, 0)) return 4;
    for (unsigned n = 0; n <= 80; ++n) {
        if (check(8, 8, n) || check(8, 104, n) || check(104, 8, n)) return 5;
        if (check(8, 16, n) || check(16, 8, n)) return 6;
        if (check(4, 3, n) || check(3, 4, n) || check(5, 13, n)) return 7;
    }
    for (unsigned i = 0; i < sizeof(buf); ++i) buf[i] = pattern(i);
    Word seed = 0xfedcba9876543210ULL;
    Word expected = (seed + buf[7] + buf[3]) ^ 23;
    if (typed_move_live(buf + 7, buf + 3, 23, seed) != expected) return 8;
    for (unsigned i = 0; i < 23; ++i)
        if (buf[7 + i] != pattern(3 + i)) return 9;

    if (typed_move_chain(buf + 64, buf + 32, buf, 31, 1.25, 4.5) != -3.25) return 10;
    for (unsigned i = 0; i < 31; ++i)
        if (buf[i] != buf[i + 32] || buf[i] != buf[i + 64]) return 11;
    return 0;
}
