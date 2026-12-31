#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef unsigned char byte;
typedef void *kernel(void *, const void *, const void *);
typedef struct { const char *name; kernel *lanes, *scalar, *mask, *scalar_mask; } comparison;

#define DECL(name) extern kernel v_##name, s_##name, v_mask_##name, s_mask_##name;
#define ROW(name) {#name, v_##name, s_##name, v_mask_##name, s_mask_##name},
#define INT_OPS(M, w) M(w##_eq) M(w##_ne) M(w##_lts) M(w##_les) M(w##_gts) M(w##_ges) \
                      M(w##_ltu) M(w##_leu) M(w##_gtu) M(w##_geu)
#define FP_OPS(M, w) M(w##_eq) M(w##_ne) M(w##_lt) M(w##_le) M(w##_gt) M(w##_ge) \
                     M(w##_ord) M(w##_uno)
#define GROUP(w, ops) \
    extern kernel v_##w##_sign, s_##w##_sign; \
    ops(DECL, w) \
    static const comparison w[] = { ops(ROW, w) };
GROUP(i8, INT_OPS)
GROUP(i16, INT_OPS)
GROUP(i32, INT_OPS)
GROUP(i64, INT_OPS)
GROUP(f32, FP_OPS)
GROUP(f64, FP_OPS)

static double real(uint64_t bits, int bytes) {
    if (bytes == 4) {
        float x;
        memcpy(&x, &bits, sizeof x);
        return x;
    }
    double x;
    memcpy(&x, &bits, sizeof x);
    return x;
}

static int predicate(int op, int fp, int bytes, uint64_t a, uint64_t b) {
    if (fp) {
        double x = real(a, bytes), y = real(b, bytes);
        int ordered = x == x && y == y;
        int flags[] = {x == y, x != y, x < y, x <= y, x > y, x >= y, ordered, !ordered};
        return flags[op];
    }
    // Flipping the sign bit maps two's-complement ordering to unsigned ordering.
    uint64_t sign = UINT64_C(1) << (8 * bytes - 1), x = a ^ sign, y = b ^ sign;
    int flags[] = {a == b, a != b, x < y, x <= y, x > y, x >= y,
                   a < b, a <= b, a > b, a >= b};
    return flags[op];
}

static int check(const char *name, const char *mode, kernel *fn, const byte *a, const byte *b,
                 const byte *expected) {
    _Alignas(16) byte out[16];
    // Overwrite the first input to exercise snapshot semantics.
    memcpy(out, a, 16);
    if (fn(out, out, b) == out && !memcmp(out, expected, 16)) return 0;
    fprintf(stderr, "%s %s failed\n", name, mode);
    return 1;
}

static int group(const comparison *ops, int fp, int bytes, kernel *sign, kernel *scalar_sign) {
    uint64_t top = UINT64_C(1) << (8 * bytes - 1);
    uint64_t inf = bytes == 4 ? 0x7f800000 : UINT64_C(0x7ff0000000000000);
    uint64_t nan = inf | (top >> (bytes == 4 ? 9 : 12)) | 1;
    uint64_t cases[] = {0, 1, top, top + 1, top - 1, top | (top - 1),
                        inf, inf | top, nan, nan | top, inf >> 1, (inf >> 1) | top};
    int count = (int)(sizeof cases / sizeof cases[0]);
    for (int i = 0; i < count; i++) for (int j = 0; j < count; j++) {
        _Alignas(16) byte a[16], b[16], expected[16], signs[16] = {0};
        for (int lane = 0; lane < 16 / bytes; ++lane) {
            uint64_t x = cases[(i + lane) % count], y = cases[(j + lane * 5) % count];
            memcpy(a + lane * bytes, &x, bytes);
            memcpy(b + lane * bytes, &y, bytes);
            if (x & top) signs[lane / 8] |= 1u << (lane % 8);
        }
        if (check(ops->name, "sign", sign, a, b, signs) ||
            check(ops->name, "scalar sign", scalar_sign, a, b, signs)) return 1;
        for (int op = 0; op < (fp ? 8 : 10); ++op) {
            const comparison *c = &ops[op];
            byte mask[16] = {0};
            for (int lane = 0; lane < 16 / bytes; ++lane) {
                uint64_t x = 0, y = 0;
                memcpy(&x, a + lane * bytes, bytes);
                memcpy(&y, b + lane * bytes, bytes);
                int bit = predicate(op, fp, bytes, x, y);
                memset(expected + lane * bytes, bit ? 255 : 0, bytes);
                if (bit) mask[lane / 8] |= 1u << (lane % 8);
            }
            if (check(c->name, "lanes", c->lanes, a, b, expected) ||
                check(c->name, "scalar", c->scalar, a, b, expected) ||
                check(c->name, "mask", c->mask, a, b, mask) ||
                check(c->name, "scalar mask", c->scalar_mask, a, b, mask)) return 1;
        }
    }
    return 0;
}

#define RUN(w, fp, bytes) group(w, fp, bytes, v_##w##_sign, s_##w##_sign)
int main(void) {
    return RUN(i8, 0, 1) || RUN(i16, 0, 2) || RUN(i32, 0, 4) || RUN(i64, 0, 8) ||
           RUN(f32, 1, 4) || RUN(f64, 1, 8);
}
