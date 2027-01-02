// Time selected loops from testing/loop_shapes.coil against their scalar form.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef uint64_t loop(void *, const void *, const void *, uint64_t, uint64_t, uint64_t);
#define LOOPS(X)                                                                  \
    X(scale32) X(scale64) X(saxpy) X(pointers) X(checked)                           \
    X(cipher) X(upper) X(halves) X(dot32) X(dot64) X(min_signed) X(count)         \
    X(conditional_sum) X(bottom) X(fill) X(stencil)                                          \
    X(folded32) X(folded64) X(varied32) X(varied64) X(sum_u8_64) X(sum_s8_32) X(sum_s16_64)   \
    X(sum_u32_64) X(sum_s32_64) X(gap_sum) X(matches) X(larger_bytes) X(distance) \
    X(dot_s8_32) X(dot_s8_64) X(dot_s16_32) X(dot_s16_64) X(dot_s32_64) X(top_byte) X(copy_sum) \
    X(blend) X(blend_literal) X(blur) X(saturate) X(checked_s32_64) X(checked_u8_64) \
    X(checked_u16_32) X(indexed)
#define DECLARE(name) extern loop name, name##_scalar;
LOOPS(DECLARE)
#define ROW(name) {#name, {name##_scalar, name}},
static const struct { const char *name; loop *modes[2]; } cases[] = {LOOPS(ROW)};

enum { samples = 7, capacity = 4096 };
static uint64_t dst[capacity], a[capacity], b[capacity];

static int compare(const void *x, const void *y) {
    double p = *(const double *)x, q = *(const double *)y;
    return (p > q) - (p < q);
}

static double measure(loop *f, uint64_t n, unsigned repetitions) {
    // The last argument but one is a bound above every length and the bits
    // of an F32 factor.
    volatile uint64_t sink = 0;
    clock_t start = clock();
    for (unsigned i = 0; i < repetitions; ++i) sink += f(dst, a, b, n, 0x3f900000, i);
    return (double)(clock() - start) * 1e9 / CLOCKS_PER_SEC / repetitions;
}

int main(void) {
    for (unsigned i = 0; i < capacity; ++i) {
        a[i] = 0x3ff0000040000000u + ((uint64_t)i << 32) + i;
        b[i] = 0x400000003f800000u + ((uint64_t)i << 32) + 7 * i;
    }
    const unsigned lengths[] = {3, 16, 64, 1024};
    printf("ns per call, scalar and packed\n%-16s", "elements");
    for (unsigned j = 0; j < 4; ++j) printf("%18u", lengths[j]);
    puts("");
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
        printf("%-16s", cases[c].name);
        for (unsigned j = 0; j < 4; ++j) {
            double times[2][samples];
            unsigned n = lengths[j], repetitions = 1500000 / (n + 8);
            for (unsigned i = 0; i < samples; ++i)
                for (unsigned k = 0; k < 2; ++k) {
                    int mode = (i + k) % 2;
                    times[mode][i] = measure(cases[c].modes[mode], n, repetitions);
                }
            for (unsigned k = 0; k < 2; ++k) qsort(times[k], samples, sizeof(double), compare);
            printf("%9.1f%9.1f", times[0][samples / 2], times[1][samples / 2]);
        }
        puts("");
    }
    return 0;
}
