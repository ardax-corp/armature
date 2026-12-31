// Fixed C layout and single-precision payloads across both register banks.
typedef unsigned long long Word;
typedef struct { unsigned tag; float value; } Tagged;
typedef struct { float value; unsigned tag; } Flipped;
typedef struct { float x, y; } Floats;
typedef union { float value; unsigned bits; } Bits;
#define PARAMS(T) T a, T b, T c, T d, T e, T f, T g, T h, Tagged t, Floats p, Flipped r
typedef struct { Word first, second; } Wide;
extern Flipped typed_both32(Tagged);
extern Flipped typed_swap32(Tagged);
extern Flipped typed_apply32(Flipped (*)(Tagged), Tagged);
extern Floats typed_float32(Floats, Flipped);
extern Tagged typed_gp32(PARAMS(Word));
extern Tagged typed_fp32(PARAMS(float));

Wide host_wide32(Tagged t) {
    return (Wide){t.tag + 11u, ~t.tag};
}

Flipped host_swap32(Tagged t) {
    return (Flipped){t.value, t.tag + 17};
}

static Flipped callback(Tagged t) {
    return (Flipped){t.value, t.tag ^ 0xa53cde07u};
}

Tagged host_gp32(PARAMS(Word)) {
    unsigned code = a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h;
    return (Tagged){code + t.tag - r.tag, t.value + 2*p.x - 3*p.y + 4*r.value};
}

Tagged host_fp32(PARAMS(float)) {
    float sum = a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*h;
    return (Tagged){t.tag ^ r.tag, sum + t.value + 2*p.x - 3*p.y + 4*r.value};
}

int main(void) {
    unsigned cases[] = {0, 0x80000000u, 0x7fc12345u, 1, 0xff800000u, 0x3f800001u};
    for (unsigned i = 0; i < sizeof cases / sizeof *cases; ++i) {
        Tagged t = {0xfffffffeu - i, ((Bits){.bits = cases[i]}).value};
        Flipped x = typed_swap32(t);
        if (x.tag != t.tag || ((Bits){.value = x.value}).bits != cases[i]) return 1;
        Flipped z = typed_both32(t);
        if (z.tag != 2*t.tag + 28 || ((Bits){.value = z.value}).bits != cases[i]) return 6;
        Flipped y = typed_apply32(callback, t);
        if (y.tag != ((t.tag + 17) ^ 0xa53cde07u) ||
            ((Bits){.value = y.value}).bits != cases[i]) return 2;
    }
    for (unsigned i = 0; i < 64; ++i) {
        Tagged t = {0x81000011u * i, i * 0.125f};
        Flipped r = {3.5f - t.value, ~t.tag};
        Floats p = {t.value - 1, 16777216.0f};
        Floats q = typed_float32(p, r);
        if (q.x != (float)(p.y + r.value) || q.y != p.x) return 3;
        p.y = i - 11.0f;
        Tagged x = typed_gp32(i,2,3,4,5,6,7,91,t,p,r);
        Tagged y = host_gp32(91,2,3,4,5,6,7,i,t,p,r);
        if (x.tag != y.tag || x.value != y.value) return 4;
        x = typed_fp32(i,2,3,4,5,6,7,91,t,p,r);
        y = host_fp32(91,2,3,4,5,6,7,i,t,p,r);
        if (x.tag != y.tag || x.value != y.value) return 5;
    }
    return 0;
}
