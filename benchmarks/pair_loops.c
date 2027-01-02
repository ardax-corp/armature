// Time loops from testing/pair_shapes.coil and testing/checked_shapes.coil
// against their scalar form, with equal arrays or a copy of a whole array.
#define _POSIX_C_SOURCE 199309L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

typedef uint64_t loop(void *, const void *, const void *, uint64_t, uint64_t, uint64_t);
#define LOOPS(X)                                                                  \
    X(mismatch8, 1) X(mismatch32, 4) X(mismatch64, 8) X(compare, 1) X(strings, 1)  \
    X(copy_string, 1) X(copy_until32, 4) X(copy_until64, 8) X(combine, 1) X(in_place, 4) \
    X(add32, 4) X(subtract64, 8) X(carry64, 8) X(borrow32, 4) X(times10, 4)
#define DECLARE(name, size) extern loop name, name##_readable, name##_scalar;
LOOPS(DECLARE)
#define ROW(name, size) {#name, {name##_scalar, name, name##_readable}, size},
static const struct { const char *name; loop *modes[3]; unsigned size; } cases[] = {LOOPS(ROW)};

enum { samples = 9, capacity = 4096 * 9 };
static unsigned char arrays[3][capacity] __attribute__((aligned(4096)));

static int compare_times(const void *x, const void *y) {
    double p = *(const double *)x, q = *(const double *)y;
    return (p > q) - (p < q);
}

static double measure(loop *f, unsigned n, unsigned repetitions) {
    // Each array has an offset of its own, as in most programs.
    volatile uint64_t sink = 0;
    struct timespec start, stop;
    clock_gettime(CLOCK_MONOTONIC, &start);
    for (unsigned i = 0; i < repetitions; ++i)
        sink += f(arrays[2] + 48, arrays[0] + 16, arrays[1] + 1000, n, 0, 0);
    clock_gettime(CLOCK_MONOTONIC, &stop);
    return ((double)(stop.tv_sec - start.tv_sec) * 1e9 + (double)(stop.tv_nsec - start.tv_nsec)) / repetitions;
}

int main(void) {
    const unsigned lengths[] = {3, 16, 64, 1024, 4096};
    printf("ns per call, scalar, packed and packed with the promise\n%-12s", "elements");
    for (unsigned j = 0; j < 5; ++j) printf("%21u", lengths[j]);
    puts("");
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
        printf("%-12s", cases[c].name);
        for (unsigned j = 0; j < 5; ++j) {
            unsigned n = lengths[j], repetitions = 200000 / (n + 8) + 50;
            double times[3][samples];
            for (unsigned i = 0; i < 3; ++i) memset(arrays[i], 1, capacity);
            // A limit, or a terminator in the same place.
            if (cases[c].size == 1) arrays[0][16 + n] = arrays[1][1000 + n] = 0;
            for (unsigned s = 0; s < samples; ++s)
                for (unsigned m = 0; m < 3; ++m)
                    times[m][s] = measure(cases[c].modes[m], n, repetitions);
            for (unsigned m = 0; m < 3; ++m) qsort(times[m], samples, sizeof(double), compare_times);
            printf(" %6.1f %6.1f %6.1f", times[0][samples / 2], times[1][samples / 2], times[2][samples / 2]);
        }
        puts("");
    }
    return 0;
}
