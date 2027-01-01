// Fixed-width GNU/Clang vector types, passed by value in the platform C ABI.
typedef unsigned char bytes __attribute__((vector_size(16)));
typedef unsigned short halves __attribute__((vector_size(16)));
typedef unsigned int words __attribute__((vector_size(16)));
typedef unsigned long long longs __attribute__((vector_size(16)));
typedef float singles __attribute__((vector_size(16)));
typedef double doubles __attribute__((vector_size(16)));

typedef unsigned __int128 bits;
extern unsigned *array_add(unsigned *, const unsigned *, const unsigned *, unsigned long);
extern unsigned *array_mix(unsigned *, const unsigned *, const unsigned *, const unsigned *, unsigned long);
extern double *array_update(double *, const double *, unsigned long);
extern double *array_delta(double *, const double *, const double *, unsigned long);
extern unsigned *packed_differences(unsigned *, const unsigned *, const unsigned *);
extern bits integer_products(bits, bits, bits, bits);
extern bits integer_products_blocks(bits, bits, bits, bits);
extern bits integer_mix(bits, bits);
extern bits integer_logic(bits, bits);
extern bits masked_bytes(bits, bits, bits);
extern bytes value_bytes(bytes, bytes);
extern bytes value_self_shift8(bytes);
extern bytes value_weave8(bytes);
extern bytes *weave8(bytes *, const bytes *);
extern bytes *weave8_scalar(bytes *, const bytes *);
extern bytes *reverse8(bytes *, const bytes *);
extern bytes *pick8(bytes *, const bytes *);
extern bytes *broadcast8(bytes *, const bytes *);
extern halves value_self_shift(halves);
extern halves value_product(halves, halves);
extern halves value_weave16(halves);
extern halves *reverse16(halves *, const halves *);
extern halves *weave16(halves *, const halves *);
extern halves *weave16_scalar(halves *, const halves *);
extern words value_reuse32(words, words);
extern words *reuse32(words *, const words *, const words *);
extern words *reuse32_scalar(words *, const words *, const words *);
extern words value_stack(words, words, words, words, words, words, words, words,
                         words, words, words, words, words, words, words, words, words);
extern longs value_last(longs, longs, longs, longs, longs, longs, longs, longs);
extern singles value_reverse(singles, singles);
extern doubles value_scale(doubles, doubles, doubles);

extern bytes poly8(bytes, bytes);
extern halves poly16(halves, halves);
extern words poly32(words, words);
extern longs poly64(longs, longs);

extern unsigned *snapshot_map(unsigned *, unsigned *, const unsigned *, int (*)(unsigned *));

static int replace_input(unsigned *a) {
    int add = a[0] == 5;
    for (unsigned i = 0; i < 4; ++i) a[i] = 100 + i;
    return add;
}

#define MAP_TEST(name, T, n) do { \
    extern T *name(T *, const T *, const T *); \
    T x[n], y[n], expected[n]; \
    for (unsigned i = 0; i < n; ++i) { \
        x[i] = (T)(i * 13); y[i] = (T)(7 + i); \
        expected[i] = (T)(x[i] - y[i]); \
    } \
    if (name(y, x, y) != y) return __LINE__; \
    for (unsigned i = 0; i < n; ++i) if (y[i] != expected[i]) return __LINE__; \
} while (0)

static unsigned check_maps(void) {
    MAP_TEST(map8, unsigned char, 16);
    MAP_TEST(map16, unsigned short, 8);
    MAP_TEST(map32, unsigned, 4);
    MAP_TEST(map64, unsigned long long, 2);
    MAP_TEST(map_single, float, 4);
    MAP_TEST(map_double, double, 2);
    for (unsigned add = 0; add < 2; ++add) {
        unsigned a[] = {4+add, 17, 0xffffffffu, 32};
        unsigned b[] = {15, 2, 17, 0};
        unsigned expected[4];
        for (unsigned i = 0; i < 4; ++i)
            expected[i] = add ? a[i]+b[i] : a[i]-b[i];
        if (snapshot_map(b, a, b, replace_input) != b) return __LINE__;
        for (unsigned i = 0; i < 4; ++i)
            if (a[i] != 100+i || b[i] != expected[i]) return __LINE__;
    }
    return 0;
}

unsigned long long run_vector_maps(void) {
    unsigned error = check_maps();
    if (error) return error;
    // A short forward overlap must observe each preceding write.
    unsigned sums[] = {7, 9, 0, 0xffffffffu, 42, 3, 5, 6, 2, 1, 0};
    unsigned ones[] = {1, 1, 1, 1, 1, 1, 1, 1, 1};
    if (array_add(sums+1, ones, sums, 9) != sums+10 || sums[10]) return __LINE__;
    for (unsigned i = 0; i < 10; ++i)
        if (sums[i] != 7+i) return __LINE__;
    double values[] = {1.5, 2.25, 3.75, 4, -5, 6};
    double offsets[] = {1, 2, -3, -4, 5};
    if (array_delta(values, values, offsets, 5) != values+5) return __LINE__;
    if (values[0] != 0.5 || values[1] != 0.25 || values[2] != 6.75 ||
        values[3] != 8 || values[4] != -10 || values[5] != 6) return __LINE__;
    if (array_delta(values+1, values, offsets, 5) != values+6) return __LINE__;
    if (values[1] != -0.5 || values[2] != -2.5 || values[3] != 0.5 ||
        values[4] != 4.5 || values[5] != -0.5) return __LINE__;
    double updated[] = {-1, 3, 5, 2, 1, 42};
    double source[] = {0x1p-27, -2, 4, 0, 0};
    if (array_update(updated, source, 5) != updated + 5) return __LINE__;
    // The product rounds before addition. Fusing the two steps changes lane zero.
    if (updated[0] != 0x1p-26 || updated[1] != 28 || updated[2] != 6 ||
        updated[3] != 6 || updated[4] != 2 || updated[5] != 42) return __LINE__;
    unsigned mixed[11];
    mixed[0] = 4;
    mixed[10] = 23;
    if (array_mix(mixed+1, ones, sums, mixed, 9) != mixed+10) return __LINE__;
    for (unsigned i = 0; i < 9; ++i)
        if (mixed[i+1] != ((8+i) ^ mixed[i])) return __LINE__;
    if (mixed[10] != 23) return __LINE__;
    unsigned output[9];
    if (array_mix(output, ones, sums, mixed, 9) != output+9) return __LINE__;
    for (unsigned i = 0; i < 9; ++i)
        if (output[i] != mixed[i+1]) return __LINE__;
    // A borrow must stop at each byte boundary. Keep both halves of
    // the mask live across the generated function-to-function call.
    bits x = ((bits)0x4001000200030004ULL << 64) | 0x9000000000000010ULL;
    bits y = ((bits)0x0100000100020003ULL << 64) | 0x0100000000000011ULL;
    // Unsigned arithmetic keeps the low bits even for promoted short lanes.
    bytes p8 = poly8((bytes)x, (bytes)y);
    halves p16 = poly16((halves)x, (halves)y);
    words p32 = poly32((words)x, (words)y);
    longs p64 = poly64((longs)x, (longs)y);
    for (unsigned i = 0; i < 16; ++i) {
        unsigned long long a = (x >> (8 * i)), b = (y >> (8 * i));
        unsigned long long p = a * a + a * b - b * b;
        if (p8[i] != (unsigned char)p) return __LINE__;
        if (!(i % 2) && p16[i / 2] != (unsigned short)p) return __LINE__;
        if (!(i % 4) && p32[i / 4] != (unsigned int)p) return __LINE__;
        if (!(i % 8) && p64[i / 8] != p) return __LINE__;
    }
    bits mask = ((bits)0xaabbccddeeff1234ULL << 64) | 0x56789abcdef01234ULL;
    bits expected = ((bits)0x3f01000100010001ULL << 64) | 0x8f000000000000ffULL;
    if (masked_bytes(x, y, mask) != (expected ^ mask)) return __LINE__;
    // A one-lane overlap would corrupt the next load in a streaming loop.
    unsigned data[] = {7, 9, 0, 0xffffffffu, 42, 3};
    if (packed_differences(data + 1, data, data + 2) != data + 1) return __LINE__;
    if (data[0] != 7 || data[1] != 7 || data[2] != 10 || data[3] != 0u - 42 ||
        data[4] != 0xfffffffcu || data[5] != 3) return __LINE__;
    bits products = 0;
    for (unsigned shift = 0; shift < 128; shift += 32) {
        unsigned int a = x >> shift, b = y >> shift;
        unsigned int c = mask >> shift, d = expected >> shift;
        products |= (bits)(a * b + c * d) << shift;
    }
    if (integer_products(x, y, mask, expected) != products) return __LINE__;
    if (integer_products_blocks(x, y, mask, expected) != products) return __LINE__;
    if (integer_logic(x, y) != (x ^ y)) return __LINE__;
    // Discard the carry from low to high before exchanging the two sums.
    typedef unsigned long long lane;
    lane lo = (lane)x, hi = (lane)(x >> 64);
    lane b_lo = (lane)y, b_hi = (lane)(y >> 64);
    expected = ((bits)((lo + b_lo) * b_hi - hi) << 64) | ((hi + b_hi) * b_lo - lo);
    if (integer_mix(x, y) != expected) return __LINE__;
    if (integer_mix((bits)-1, 1) != ((bits)1 << 64)) return __LINE__;
    return 0;
}

unsigned long long run_vector_lanes(void) {
    bytes b = value_bytes((bytes){1,2,3,4,5,6,7,8,9,10,11,12,13,14,15,16},
                          (bytes){0});
    for (unsigned i = 0; i < 16; ++i)
        if (b[i] != 255 - i) return __LINE__;
    // One register supplies both the data and the shift counts.
    bytes pattern8 = {0, 1, 0x81, 255, 127, 0xac, 128, 0x23, 3, 5, 6, 8, 16, 32, 63, 193};
    bytes shifted8 = value_self_shift8(pattern8);
    for (unsigned i = 0; i < 16; ++i) {
        unsigned n = pattern8[i] & 7;
        if (shifted8[i] != (unsigned char)(((pattern8[i] ^ 128u) >> n) - (128u >> n)))
            return __LINE__;
    }
    // All sixteen differences are distinct, including values above 127.
    bytes packed8 = pattern8, scalar8 = pattern8, woven8 = value_weave8(pattern8);
    bytes reversed8 = pattern8, picked8 = pattern8, repeated8 = pattern8;
    if (weave8(&packed8, &packed8) != &packed8 ||
        weave8_scalar(&scalar8, &scalar8) != &scalar8 ||
        reverse8(&reversed8, &reversed8) != &reversed8 ||
        pick8(&picked8, &picked8) != &picked8 ||
        broadcast8(&repeated8, &repeated8) != &repeated8) return __LINE__;
    const unsigned first8[] = {11, 2, 13, 9, 0, 15, 8, 4, 2, 7, 3, 14, 6, 11, 12, 10};
    const unsigned second8[] = {0, 7, 5, 4, 3, 8, 11, 15, 1, 6, 14, 9, 13, 10, 12, 2};
    for (unsigned i = 0; i < 16; ++i) {
        unsigned j = second8[i];
        unsigned char want = (unsigned char)(pattern8[first8[j]] - pattern8[j]);
        if (woven8[i] != want || packed8[i] != want || scalar8[i] != want) return __LINE__;
        if (reversed8[i] != pattern8[15 - i] || picked8[i] != pattern8[(i*i + 1) % 16] ||
            repeated8[i] != pattern8[15]) return __LINE__;
    }
    halves pattern16 = {0, 1, 0x8001, 0xffff, 0x7fff, 0xabc4, 0x8000, 0x1233};
    // Compare both pointer paths in place and the by-value ABI against
    // independent lane arithmetic on the original input.
    halves packed = pattern16, scalar = pattern16;
    halves woven = value_weave16(pattern16);
    if (weave16(&packed, &packed) != &packed ||
        weave16_scalar(&scalar, &scalar) != &scalar) return __LINE__;
    const unsigned first[] = {5, 0, 7, 6, 1, 4, 3, 2};
    const unsigned second[] = {6, 3, 4, 1, 7, 0, 5, 2};
    for (unsigned i = 0; i < 8; ++i) {
        unsigned j = second[i];
        unsigned short want = (unsigned short)(pattern16[first[j]] - pattern16[j]);
        if (woven[i] != want || packed[i] != want || scalar[i] != want) return __LINE__;
    }
    halves reversed = pattern16;
    if (reverse16(&reversed, &reversed) != &reversed) return __LINE__;
    for (unsigned i = 0; i < 8; ++i)
        if (reversed[i] != pattern16[7 - i]) return __LINE__;
    halves shifted = value_self_shift(pattern16);
    for (unsigned i = 0; i < 8; ++i) {
        unsigned n = pattern16[i] & 15;
        if (shifted[i] != (unsigned short)(((pattern16[i] ^ 32768u) >> n) - (32768u >> n)))
            return __LINE__;
    }
    halves h = value_product((halves){1,2,3,4,5,6,7,8},
                             (halves){65535,65535,65535,65535,65535,65535,65535,65535});
    for (unsigned i = 0; i < 8; ++i)
        if (h[i] != 65535 - i) return __LINE__;
    // Keep the left input live across both multiplication and subtraction.
    words lhs = {3, 0xfffffffdu, 0x80000001u, 0x12345678u};
    words rhs = {7, 0x40000002u, 11, 0xabcdef01u};
    words value = value_reuse32(lhs, rhs), right = rhs, left = lhs;
    if (reuse32(&right, &lhs, &right) != &right ||
        reuse32_scalar(&left, &left, &rhs) != &left) return __LINE__;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned x32 = lhs[i], y32 = rhs[i];
        unsigned want = ((x32 - x32 * y32) ^ (x32 + x32)) + x32;
        if (value[i] != want || right[i] != want || left[i] != want) return __LINE__;
    }
    words a = {1,2,3,4}, z = {0};
    words w = value_stack(a,a,a,a,a,a,a,a, (words){9,10,11,12},
                          z,z,z,z,z,z,z, (words){20,19,18,17});
    for (unsigned i = 0; i < 4; ++i)
        if (w[i] != 10 * i - 3) return __LINE__;
    longs zero = {0}, pattern = {0x123456789abcdef0ULL, 0xfedcba9876543210ULL};
    longs last = value_last(zero,zero,zero,zero,zero,zero,zero,pattern);
    if (last[0] != pattern[0] || last[1] != pattern[1]) return __LINE__;
    singles f = value_reverse((singles){1,-2,3,-4}, (singles){2,3,4,5});
    if (f[0] != -9 || f[1] != -1 || f[2] != -5 || f[3] != -1) return __LINE__;
    doubles d = value_scale((doubles){99,101}, (doubles){3,-4}, (doubles){1.5,-2.5});
    if (d[0] != 6 || d[1] != 7.5) return __LINE__;
    return 0;
}

// Native and RVV runners use a single entry. The emulator bounds each group.
unsigned long long run_vector_value(void) {
    unsigned long long status = run_vector_maps();
    return status ? status : run_vector_lanes();
}

#ifdef NATIVE_TEST
typedef unsigned char byte;
extern byte *shl8(byte *, const byte *, const byte *);
extern byte *shru8(byte *, const byte *, const byte *);
extern byte *shrs8(byte *, const byte *, const byte *);
extern byte *shift_sum8(byte *, const byte *, const byte *);

typedef unsigned short half;
extern half *shl16(half *, const half *, const half *);
extern half *shru16(half *, const half *, const half *);
extern half *shrs16(half *, const half *, const half *);

// Vary each count independently and include high bits that must be ignored.
static int check_halves(void) {
    half x[8], y[8], left[8], right[8], sign[8];
    for (unsigned a = 0; a < 65536; ++a) {
        for (unsigned i = 0; i < 8; ++i) x[i] = (half)(a + i * 8191);
        for (unsigned base = 0; base < 16; ++base) {
            for (unsigned i = 0; i < 8; ++i) y[i] = (half)((a << 4) + base + i);
            shl16(left, x, y);
            shru16(right, x, y);
            shrs16(sign, x, y);
            for (unsigned i = 0; i < 8; ++i) {
                unsigned n = y[i] & 15, v = x[i];
                if (left[i] != (half)(v << n)) return __LINE__;
                if (right[i] != v >> n) return __LINE__;
                if (sign[i] != (half)(((v ^ 32768u) >> n) - (32768u >> n))) return __LINE__;
            }
        }
    }
    return 0;
}

// Exercise arithmetic shifts with independent counts in the sign and
// magnitude lanes. Each count also carries unrelated high bits.
#define CHECK_SIGNED_SHIFT(fn, T, lanes, bits) do { \
    extern T *fn(T *, const T *, const T *); \
    T data[lanes], counts[lanes], expected[lanes]; \
    T sign = (T)1 << (bits - 1); \
    for (unsigned base = 0; base < bits; ++base) { \
        for (unsigned i = 0; i < lanes; ++i) { \
            T value = (T)(0x9e3779b97f4a7c15ULL * (base + i + 1)); \
            data[i] = value; \
            counts[i] = (T)(0xabcdef0180000000ULL + base + 13 * i); \
            unsigned n = counts[i] & (bits - 1); \
            expected[i] = ((value ^ sign) >> n) - (sign >> n); \
        } \
        if (fn(counts, data, counts) != counts) return __LINE__; \
        for (unsigned i = 0; i < lanes; ++i) \
            if (counts[i] != expected[i]) return __LINE__; \
    } \
} while (0)

static byte signed_right(byte value, unsigned count) {
    // Bias the sign bit before shifting to avoid signed C shifts.
    return (byte)(((value ^ 128u) >> count) - (128u >> count));
}

int main(void) {
    int status = (int)run_vector_value();
    if (status) return status;
#ifdef __riscv
    CHECK_SIGNED_SHIFT(shrs32, unsigned, 4, 32);
    CHECK_SIGNED_SHIFT(shrs64, unsigned long long, 2, 64);
#else
    CHECK_SIGNED_SHIFT(shrs32_packed, unsigned, 4, 32);
    CHECK_SIGNED_SHIFT(shrs64_packed, unsigned long long, 2, 64);
#endif
    status = check_halves();
    if (status) return status;
    // Sweep all value/count pairs in every lane, with differing high
    // bits in neighboring bytes to detect cross-lane contamination.
    byte x[16], y[16], left[16], right[16], sign[16], chain[16];
    for (unsigned a = 0; a < 256; ++a) {
        for (unsigned i = 0; i < 16; ++i) x[i] = (byte)(a + 73 * i);
        for (unsigned base = 0; base < 256; ++base) {
            for (unsigned i = 0; i < 16; ++i) y[i] = (byte)(base + 157 * i);
            shl8(left, x, y);
            shru8(right, x, y);
            shrs8(sign, x, y);
            shift_sum8(chain, x, y);
            for (unsigned i = 0; i < 16; ++i) {
                unsigned n = y[i] & 7, v = x[i];
                byte sum = (byte)(v + y[i]);
                if (left[i] != (byte)(v << n)) return __LINE__;
                if (right[i] != v >> n) return __LINE__;
                if (sign[i] != signed_right(x[i], n)) return __LINE__;
                if (chain[i] != (byte)(signed_right(sum, n) + (sum >> (v & 7)))) return __LINE__;
            }
        }
    }
    return 0;
}
#endif
