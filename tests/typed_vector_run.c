// Keep the cross-target runner independent of target system headers.
typedef unsigned char Byte;
typedef unsigned short Half;
typedef unsigned int Word;
typedef unsigned long long Wide;

#define DECLARE(name, type) extern type *name(type *, const type *, const type *)
DECLARE(bytes16, Byte);
DECLARE(shift8, Half);
DECLARE(reverse4, Word);
DECLARE(product2, Wide);
DECLARE(mix4, float);
DECLARE(divide2, double);

extern void delta4(float *, const float *, const float *);
extern Wide reverse_words(Wide, Wide);
extern void copy4(Word *, const Word *);

int main(void) {
    Byte a[18], b[16];
    for (unsigned i = 0; i < 18; ++i) a[i] = (Byte)(250 + i);
    for (unsigned i = 0; i < 16; ++i) b[i] = (Byte)(3 * i + 17);
    if (bytes16(a + 1, a, b) != a + 1 || a[0] != 250 || a[17] != 11) return 1;
    for (unsigned i = 0; i < 16; ++i) {
        Byte x = (Byte)(250 + i);
        if (a[i + 1] != (Byte)((x + b[i]) ^ x)) return 2;
    }
    Half u[] = {1, 2, 3, 4, 5, 6, 7, 8}, shifts[] = {0, 15, 16, 17, 18, 19, 20, 65535};
    if (shift8(u, u, shifts) != u) return 3;
    for (unsigned i = 0; i < 8; ++i)
        if (u[i] != (Half)((i + 1) << (shifts[i] & 15))) return 4;
    Word x[] = {4, 7, 9, 0xffffffffU}, y[] = {2, 1, 2, 2};
    if (reverse4(y, x, y) != y || y[0] != 1 || y[1] != 11 || y[2] != 8 || y[3] != 6)
        return 5;
    Wide p[] = {0xffffffffffffffffULL, 0x100000001ULL}, q[] = {7, 0x100000001ULL};
    if (product2(p, p, q) != p || p[0] != 0xffffffffffffffffULL - 6 || p[1] != 0x200000001ULL)
        return 6;
    float f[] = {-4, 1, 3, 0.5f}, g[] = {2, 3, 4, 5};
    if (mix4(g, f, g) != g || g[0] != -12 || g[1] != 4 || g[2] != 15 || g[3] != 3)
        return 7;
    double d[] = {1, -3}, e[] = {4, 2};
    if (divide2(d, d, e) != d || d[0] != 0.25 || d[1] != -1.5) return 8;
    copy4(x, y);
    for (unsigned i = 0; i < 4; ++i)
        if (x[i] != y[i]) return 9;
    float z[] = {17, 7, -4, 5, 10, 23};
    delta4(z, z, f);
    if (z[0] != 17 || z[1] != 11 || z[2] != -5 || z[3] != 2 || z[4] != 9.5f || z[5] != 23)
        return 10;
    if (reverse_words(0, 0x12345678abcdef01ULL) != 0xabcdef0112345678ULL) return 11;
    return 0;
}
