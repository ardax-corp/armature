// Fixed-width default C vector ABI, including unused argument positions.
typedef unsigned int words4 __attribute__((vector_size(16)));
typedef float singles4 __attribute__((vector_size(16)));
typedef double doubles2 __attribute__((vector_size(16)));
extern singles4 value_affine(singles4, float, float);
extern singles4 value_offsets(singles4, float, float, float, float, float,
                              float, float, float, float, float, singles4);
extern doubles2 value_doubles(double, doubles2, double, double, double, double,
                              double, double, doubles2, double);
extern singles4 value_reverse(singles4, singles4);
extern words4 value_words(words4, words4, words4, words4, words4, words4,
                          words4, words4, words4, words4, words4, words4,
                          words4, words4, words4, words4, words4);

typedef unsigned char bytes16 __attribute__((vector_size(16)));
typedef unsigned short halves8 __attribute__((vector_size(16)));
typedef unsigned long long longs2 __attribute__((vector_size(16)));
extern bytes16 product8(bytes16, bytes16, bytes16, bytes16);
extern bytes16 shift_bytes(bytes16, bytes16, bytes16);
extern halves8 shift_halves(halves8, halves8, halves8);
extern words4 self_shift32(words4);
extern longs2 self_shift64(longs2);
extern words4 shift_mix32(words4, words4);
extern longs2 shift_mix64(longs2, longs2);
extern words4 *inline_shift32(words4 *, const words4 *, const words4 *);
extern longs2 *inline_shift64(longs2 *, const longs2 *, const longs2 *);
extern halves8 product16(halves8, halves8, halves8, halves8);
extern words4 product32(words4, words4, words4, words4);
extern longs2 product64(longs2, longs2, longs2, longs2);
extern words4 *inline_words(words4 *, const words4 *, const words4 *, const words4 *, const words4 *);
extern double inline_product(words4 *, const words4 *, const words4 *, double);

// The four live inputs plus the two product temporaries exactly fill
// the volatile XMM bank on Windows. Multiplication wraps per lane.
#define CHECK_PRODUCT(fn, vector, lane, lanes) do { \
    vector a0 = (vector)x, a1 = (vector)y, a2 = (vector)(x ^ y), a3 = (vector)w; \
    vector got_product = fn(a0, a1, a2, a3); \
    for (int j = 0; j < lanes; ++j) { \
        unsigned long long left = a0[j], right = a1[j], square = a2[j]; \
        lane expected = (lane)((left * right + square * square) ^ a3[j]); \
        if (got_product[j] != expected) return 0; \
    } \
} while (0)

typedef union { singles4 v; doubles2 d; float f; double g; } vector_cell;
typedef singles4 (*offsets_fn)(singles4, float, float, float, float, float,
                              float, float, float, float, float, singles4);
typedef doubles2 (*doubles_fn)(double, doubles2, double, double, double, double,
                              double, double, doubles2, double);
extern vector_cell *typed_offsets(offsets_fn, vector_cell *, const vector_cell *);
extern vector_cell *typed_named(offsets_fn, vector_cell *, const vector_cell *);
extern singles4 *typed_planned(singles4 (*)(singles4, singles4), singles4 *, const singles4 *);
extern vector_cell *invoke_offsets(offsets_fn, vector_cell *, const vector_cell *);
extern vector_cell *invoke_doubles(doubles_fn, vector_cell *, const vector_cell *);
extern singles4 *typed_invoke(singles4 (*)(singles4, singles4), singles4 *, const singles4 *);
extern vector_cell *invoke_vec(singles4 (*)(singles4, singles4), vector_cell *, const vector_cell *);

static singles4 summarise(singles4 x, float a, float b, float c, float d, float e,
                          float f, float g, float h, float i, float j, singles4 y) {
    return x - y + (singles4){a + b, c - d, e + f + g, h - i + j};
}

static doubles2 double_sum(double a, doubles2 x, double b, double c, double d,
                           double e, double f, double g, doubles2 y, double h) {
    return x + y + (doubles2){a - b + c - d, e + f - g + h};
}

typedef singles4 (*many_fn)(singles4, double, float, singles4, singles4, singles4,
                            singles4, singles4);
extern double typed_many(many_fn, singles4 *, float, double);

static singles4 combine_many(singles4 a, double x, float y, singles4 b, singles4 c,
                             singles4 d, singles4 e, singles4 f) {
    return a - b + c + d - e + f + (singles4){(float)x, y, (float)-x, -y};
}

static int check_vector_callbacks(void) {
    singles4 many[6];
    for (int i = 0; i < 6; ++i)
        many[i] = (singles4){i, 1 + i, 2 - i, 3 * i};
    singles4 combined = combine_many(many[0], -2.25, 1.5f, many[1], many[2],
                                      many[3], many[4], many[5]);
    if (typed_many(combine_many, many, 1.5f, -2.25) != -4.5) return 0;
    for (int i = 0; i < 4; ++i)
        if (many[0][i] != combined[i]) return 0;
    vector_cell cells[12], out;
    singles4 x = {2, -3, 5, 6}, y = {4, 1, 2, -7};
    cells[0].v = x;
    cells[11].v = y;
    for (int i = 1; i < 11; ++i) cells[i].f = i;
    if (invoke_offsets(summarise, &out, cells) != &out) return 0;
    singles4 expected = {1, -5, 21, 22};
    for (int i = 0; i < 4; ++i)
        if (out.v[i] != expected[i] || cells[0].v[i] != x[i] || cells[11].v[i] != y[i]) return 0;
    if (typed_offsets(summarise, &out, cells) != &out) return 0;
    for (int i = 0; i < 4; ++i)
        if (out.v[i] != expected[i]) return 0;
    if (typed_named(0, &out, cells) != &out) return 0;
    for (int i = 0; i < 4; ++i)
        if (out.v[i] != y[i] - x[i] + 1) return 0;
    cells[1].v = y;
    if (invoke_vec(value_reverse, cells, cells) != cells) return 0;
    for (int i = 0; i < 4; ++i)
        if (cells[0].v[i] != x[3-i] - y[3-i]) return 0;
    singles4 copy = x;
    if (typed_invoke(value_reverse, &copy, &y) != &copy) return 0;
    for (int i = 0; i < 4; ++i)
        if (copy[i] != cells[0].v[i]) return 0;
    copy = x;
    if (typed_planned(value_reverse, &copy, &y) != &copy) return 0;
    for (int i = 0; i < 4; ++i)
        if (copy[i] != cells[0].v[i]) return 0;
    for (int i = 0; i < 10; ++i) cells[i].g = i + 0.5;
    cells[1].d = (doubles2){-2, 4};
    cells[8].d = (doubles2){3, 8};
    if (invoke_doubles(double_sum, &out, cells) != &out) return 0;
    return out.d[0] == -2 && out.d[1] == 26;
}

// Every lane sees every effective count, including with high bits set.
// Compare the by-value result with inline code overwriting either input.
static int check_wide_shifts(unsigned base) {
    words4 x = {0x80000000u + base, ~base, base + 31, 0x7fffffffu - base};
    words4 y = {base, 0x80000000u + base + 1, ~base, 63 - base};
    words4 sx = self_shift32(x), mix = shift_mix32(x, y), out = y;
    if (inline_shift32(&out, &x, &out) != &out) return 0;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned n = y[i] & 31, m = x[i] & 31, sign = 1u << 31;
        if (sx[i] != (((x[i] ^ sign) >> m) - (sign >> m))) return 0;
        if (mix[i] != ((x[i] << n) ^ (x[i] >> n)) || out[i] != mix[i]) return 0;
    }
    longs2 a = {0x8000000080000000ULL + base, 0x7fffffff0000003fULL - base};
    longs2 b = {~(unsigned long long)base, 0xaaaaaaaa00000000ULL + base};
    longs2 sa = self_shift64(a), mixed = shift_mix64(a, b), dst = a;
    if (inline_shift64(&dst, &dst, &b) != &dst) return 0;
    for (unsigned i = 0; i < 2; ++i) {
        unsigned n = b[i] & 63, m = a[i] & 63;
        unsigned long long sign = 1ULL << 63;
        if (sa[i] != (((a[i] ^ sign) >> m) - (sign >> m))) return 0;
        if (mixed[i] != ((a[i] << n) ^ (a[i] >> n)) || dst[i] != mixed[i]) return 0;
    }
    return 1;
}

static int check_vectors(unsigned int a, unsigned int b) {
    if (!check_vector_callbacks() || !check_wide_shifts(a & 63)) return 0;
    singles4 input = {1, -2, 3, -4}, other = {8, 3, 5, 11};
    singles4 affine = value_affine(input, -1.5f, 4);
    singles4 offsets = value_offsets(input, 1, 2, 3, 4, 5, 6, 7, 8, -9, 10, other);
    for (int i = 0; i < 4; ++i) {
        if (affine[i] != input[i] * -1.5f + 4) return 0;
        if (offsets[i] != other[i] - input[i] - 17) return 0;
    }
    doubles2 pair = value_doubles(2.5, (doubles2){-2, 4}, 2, 3, 4, 5, 6, 7,
                                   (doubles2){8, 16}, -0.5);
    if (pair[0] != -13.5 || pair[1] != -6.5) return 0;
    singles4 got = value_reverse((singles4){1,-2,3,-4}, (singles4){2,3,4,5});
    if (got[0] != -9 || got[1] != -1 || got[2] != -5 || got[3] != -1) return 0;
    words4 x = {a, b, ~a, ~b};
    words4 y = {b, a, 17, 0x80000000u};
    words4 z = {1, 2, 3, 4};
    words4 w = {9, 8, 7, 6};
    CHECK_PRODUCT(product8, bytes16, unsigned char, 16);
    CHECK_PRODUCT(product16, halves8, unsigned short, 8);
    CHECK_PRODUCT(product32, words4, unsigned int, 4);
    CHECK_PRODUCT(product64, longs2, unsigned long long, 2);
    bytes16 values = (bytes16)x, factors = (bytes16)y, amounts = (bytes16)w;
    bytes16 result8 = shift_bytes(values, factors, amounts);
    for (int i = 0; i < 16; ++i) {
        unsigned char product = (unsigned char)(values[i] * factors[i]);
        if (result8[i] != ((product >> (amounts[i] & 7)) ^ factors[i])) return 0;
    }
    halves8 data = (halves8)x, counts = (halves8)y, bias = (halves8)w;
    halves8 shifted = shift_halves(data, counts, bias);
    for (int i = 0; i < 8; ++i) {
        unsigned sum = (data[i] >> (counts[i] & 15)) + bias[i];
        if (shifted[i] != (unsigned short)(sum ^ counts[i])) return 0;
    }
    words4 out = w;
    // The destination may alias the stack-passed input.
    if (inline_words(&out, &x, &y, &z, &out) != &out) return 0;
    for (int i = 0; i < 4; ++i)
        if (out[i] != ((x[i] * y[i] + z[i] * z[i]) ^ w[i])) return 0;
    if (inline_product(&out, &x, &y, -17.25) != -17.25) return 0;
    for (int i = 0; i < 4; ++i)
        if (out[i] != (x[i] + y[i]) * y[i]) return 0;
    words4 zero = {0};
    words4 result = value_words(x, zero, z, y, w, zero, zero, zero,
                                x, zero, zero, zero, zero, zero, zero, zero, y);
    for (int i = 0; i < 4; ++i) {
        unsigned int expected = ((y[i] - x[i]) + (y[i] + w[i])) ^ (z[i] ^ x[i]);
        if (result[i] != expected) return 0;
    }
    return 1;
}

#undef CHECK_PRODUCT

#ifdef VECTOR_MAIN
int main(void) {
    for (unsigned base = 0; base < 64; ++base)
        if (!check_wide_shifts(base)) return 1;
    return !(check_vectors(0, ~0u) && check_vectors(13, 37));
}
#endif
