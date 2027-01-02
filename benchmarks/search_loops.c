// Time selected loops from testing/search_shapes.coil against their scalar
// form, with the match at the last element or only after it.
#define _POSIX_C_SOURCE 199309L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef uint64_t loop(void *, const void *, const void *, uint64_t, uint64_t, uint64_t);
#define LOOPS(X)                                                                  \
    X(find8, 1, 7) X(find16, 2, 7) X(find32, 4, 7) X(find64, 8, 7)                 \
    X(length, 1, 0) X(countdown, 4, 7) X(above, 4, 7) X(at_least, 1, 200)            \
    X(letters, 1, 0) X(plain, 1, 0) X(less_f32, 4, 0x3f800000)                      \
    X(product64, 8, 0)
#define DECLARE(name, size, k) extern loop name, name##_readable, name##_scalar;
LOOPS(DECLARE)
#define ROW(name, size, k) {#name, {name##_scalar, name, name##_readable}, size, k},
static const struct { const char *name; loop *modes[3]; unsigned size; uint64_t k; } cases[] = {LOOPS(ROW)};

enum { samples = 9, capacity = 4096 * 8 };
static unsigned char a[capacity + 64] __attribute__((aligned(4096)));

static int compare(const void *x, const void *y) {
    double p = *(const double *)x, q = *(const double *)y;
    return (p > q) - (p < q);
}

static double measure(loop *f, const unsigned char *p, uint64_t n, uint64_t k, unsigned repetitions) {
    volatile uint64_t sink = 0;
    struct timespec start, stop;
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (unsigned i = 0; i < repetitions; ++i) sink += f(0, p, 0, n, k, i & 3);
    clock_gettime(CLOCK_MONOTONIC, &stop);
    return ((double)(stop.tv_sec - start.tv_sec) * 1e9 + (double)(stop.tv_nsec - start.tv_nsec)) / repetitions;
}

int main(void) {
    // A limit or a terminator at each length, then a match after three
    // elements of a long array.
    const unsigned lengths[] = {3, 16, 64, 1024, 3};
    printf("ns per call, scalar, packed and packed with the promise\n%-12s", "elements");
    for (unsigned j = 0; j < 4; ++j) printf("%21u", lengths[j]);
    puts("           3 of 1024");
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
        unsigned size = cases[c].size;
        printf("%-12s", cases[c].name);
        for (unsigned j = 0; j < 5; ++j) {
            double times[3][samples];
            unsigned n = lengths[j], repetitions = 200000 / (n + 8) + 100;
            // Letters pass every test here. F32 elements are 2.0.
            unsigned char *p = a + 16;
            memset(p, 'b', capacity);
            for (unsigned i = 0; size == 4 && i < 2048; ++i) memcpy(p + 4 * i, &(uint32_t){0x40000000}, 4);
            int small = !strcmp(cases[c].name, "above") || size == 8 && !cases[c].k;
            if (small) memset(p, 0, capacity);
            uint64_t stop = small ? (size == 8 ? 1ull << 60 : 8) : !strcmp(cases[c].name, "plain") ? 200 : cases[c].k;
            if (!strcmp(cases[c].name, "less_f32")) stop = 0;
            memcpy(p + n * size, &stop, size);
            uint64_t limit = j == 4 ? 1024 : n;
            for (unsigned i = 0; i < samples; ++i)
                for (unsigned k = 0; k < 3; ++k) {
                    unsigned mode = (i + k) % 3;
                    times[mode][i] = measure(cases[c].modes[mode], p, limit, cases[c].k, repetitions);
                }
            for (unsigned k = 0; k < 3; ++k) qsort(times[k], samples, sizeof(double), compare);
            printf("%7.1f%7.1f%7.1f", times[0][samples / 2], times[1][samples / 2], times[2][samples / 2]);
        }
        puts("");
    }
    return 0;
}
