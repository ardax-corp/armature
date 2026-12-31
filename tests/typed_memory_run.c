// Execute typed scalar memory operations against caller-owned storage.
typedef unsigned long long Word;
typedef struct { unsigned tag; float value; } Tagged;
typedef union { float value; unsigned bits; } Bits;
typedef struct {
    unsigned char guard, byte;
    unsigned short half;
    unsigned pad;
    long long s8;
    unsigned u8;
    int s16;
    Word u16;
} Fields;
_Static_assert(sizeof(Fields) == 32, "field layout");

extern float typed_prefix(float *, unsigned, float);
extern double typed_swap64(double *, double);
extern _Bool typed_flag(unsigned char *);
extern Word typed_narrow(Fields *, Word);
extern Tagged typed_fields(Tagged *, Tagged);
extern Word typed_alias(Word *, const Word *, Word);

extern float typed_counted(Word, unsigned, _Bool, Word, Word, Word, Word, Word, Word,
                           float, float, float, float, float, float, float, float, float,
                           float (*)(float, float));

float host_step(float sum, float x) { return sum + x; }

int main(void) {
    if (typed_prefix(0, 0, 7.5f) != 7.5f) return 1;
    float a[] = {-3, 16777216, 1, -16777216, 0.125f, -5};
    if (typed_prefix(a + 1, 4, 0) != 0.125f || a[0] != -3 || a[1] != 16777216 ||
        a[2] != 16777216 || a[3] != 0 || a[4] != 0.125f || a[5] != -5) return 2;
    double d[] = {7.25, 9.5};
    if (typed_swap64(d + 1, -3.75) != 7.25 || d[0] != -3.75 || d[1] != 9.5) return 3;
    unsigned char b[] = {44, 0, 99, 33};
    for (unsigned i = 0; i < 256; ++i) {
        b[1] = i;
        if (typed_flag(b) != (i != 0) || b[2] != (i != 0) ||
            b[0] != 44 || b[1] != i || b[3] != 33) return 4;
        Fields f = {0};
        f.guard = 77;
        f.pad = 0x12345678;
        Word x = 0xabcde00000000000ULL | (i * 257u);
        if (typed_narrow(&f, x) != x || f.byte != i || f.half != i * 257u ||
            f.guard != 77 || f.pad != 0x12345678 || f.s8 != (signed char)i ||
            f.u8 != i || f.s16 != (short)(i * 257u) || f.u16 != i * 257u) return 5;
    }
    Tagged t = {17, (Bits){.bits = 0x7fc13579}.value};
    Tagged old = typed_fields(&t, (Tagged){42, -0.0f});
    if (old.tag != 17 || (Bits){.value = old.value}.bits != 0x7fc13579 ||
        t.tag != 42 || (Bits){.value = t.value}.bits != 0x80000000u) return 6;
    Word x = 0, y = 81;
    if (typed_alias(&x, &y, 55) != 81 || x != 55 || y != 81) return 7;
    if (typed_alias(&x, &x, 99) != 99 || x != 99) return 8;
    for (unsigned n = 1; n <= 32; ++n) {
        float got = typed_counted(17, n, n & 1, 3, 4, 5, 6, 7, 11,
                                  -5, 10, 11, 12, 13, 14, 15, 16, 0.25f, host_step);
        if (got != 12 + n * 11.25f + (n & 1)) return 9;
    }
    return 0;
}
