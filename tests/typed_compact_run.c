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
extern Floats typed_relay32(Floats (*)(Floats, Flipped), Floats, Flipped);

static Floats select_fields(Floats p, Flipped r) {
    return (Floats){r.value, p.x};
}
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
    // No arithmetic on the payload. Check the full word even for NaNs.
    const unsigned cases[] = {0, 0x80000000u, 0x7fc12345u, 1, 0xff800000u, 0x3f800001u};
    unsigned state = 0x84721f91u;
    for (unsigned i = 0; i < 256; ++i) {
        state = state * 1664525u + 1013904223u;
        unsigned bits = i < sizeof cases / sizeof *cases ? cases[i] : state;
        Tagged t = {0xfffffffeu - 0x71370001u * i, ((Bits){.bits = bits}).value};
        Flipped x = typed_swap32(t);
        if (x.tag != t.tag || ((Bits){.value = x.value}).bits != bits) return 1;
        Flipped z = typed_both32(t);
        if (z.tag != 2*t.tag + 28 || ((Bits){.value = z.value}).bits != bits) return 6;
        Flipped y = typed_apply32(callback, t);
        if (y.tag != ((t.tag + 17) ^ 0xa53cde07u) ||
            ((Bits){.value = y.value}).bits != bits) return 2;
        Floats pass = typed_relay32(select_fields, (Floats){t.value, 1.5f},
                                    (Flipped){-0.0f, t.tag});
        if (((Bits){.value = pass.x}).bits != 0x80000000u ||
            ((Bits){.value = pass.y}).bits != bits) return 8;
        // The first float is forwarded as the second field without rounding.
        Floats p = typed_float32((Floats){t.value, 1.5f}, (Flipped){2.0f, t.tag});
        if (p.x != 3.5f || ((Bits){.value = p.y}).bits != bits) return 7;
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
