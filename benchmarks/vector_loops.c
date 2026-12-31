// Link with the host Linux object emitted by examples/vector.coil.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

typedef uint32_t *array_op(uint32_t *, const uint32_t *, const uint32_t *, uint64_t);
extern array_op array_add, array_add_scalar;
typedef double *update_op(double *, const double *, uint64_t);
extern update_op array_update, array_update_scalar;

enum { capacity = 4096, samples = 7 };
static uint32_t a[capacity], b[capacity], dst[capacity];

static double measure(array_op *add, unsigned n, unsigned repetitions) {
    dst[n - 1] = 0;
    clock_t start = clock();
    for (unsigned j = 0; j < repetitions; ++j) add(dst, a, b, n);
    clock_t end = clock();
    if (start == (clock_t)-1 || end == (clock_t)-1) exit(EXIT_FAILURE);
    for (unsigned i = 0; i < n; ++i)
        if (dst[i] != a[i] + b[i]) exit(EXIT_FAILURE);
    return (double)(end - start) * 1e9 / CLOCKS_PER_SEC / repetitions;
}

// Start below the source so repeated updates converge without overflow.
static double measure_update(unsigned mode, unsigned n, unsigned repetitions, int check) {
    static double src[capacity], dest[2][capacity];
    update_op *update = mode ? array_update : array_update_scalar;
    for (unsigned i = 0; i < n; ++i) {
        src[i] = (i % 31) / 32.0;
        dest[mode][i] = src[i] - 0.25;
    }
    clock_t start = clock();
    for (unsigned i = 0; i < repetitions; ++i) update(dest[mode], src, n);
    clock_t end = clock();
    if (start == (clock_t)-1 || end == (clock_t)-1) exit(EXIT_FAILURE);
    // Compare the two modes after both have run the same number of updates.
    if (check) {
        for (unsigned i = 0; i < n; ++i)
            if (dest[0][i] != dest[1][i]) exit(EXIT_FAILURE);
    }
    return (double)(end - start) * 1e9 / CLOCKS_PER_SEC / repetitions;
}

static int compare(const void *lhs, const void *rhs) {
    double x = *(const double *)lhs, y = *(const double *)rhs;
    return (x > y) - (x < y);
}

int main(void) {
    for (unsigned i = 0; i < capacity; ++i) {
        a[i] = 0x7fffffffu * i;
        b[i] = 13u * i + 7;
    }
    const unsigned lengths[] = {1, 3, 4, 5, 16, 63, 64, 256, 4096};
    array_op *modes[] = {array_add_scalar, array_add};
    puts("elements   add scalar   add guarded   update scalar   update guarded   (ns/call)");
    for (unsigned i = 0; i < sizeof lengths / sizeof lengths[0]; ++i) {
        unsigned n = lengths[i], repetitions = 8000000 / (n + 4);
        double times[4][samples];
        for (unsigned j = 0; j < samples; ++j) {
            for (unsigned k = 0; k < 2; ++k) {
                unsigned mode = (j + k) % 2;
                times[mode][j] = measure(modes[mode], n, repetitions);
                times[2+mode][j] = measure_update(mode, n, repetitions, k == 1);
            }
        }
        for (unsigned k = 0; k < 4; ++k)
            qsort(times[k], samples, sizeof(double), compare);
        printf("%8u %12.2f %10.2f %15.2f %13.2f\n", n, times[0][samples / 2],
               times[1][samples / 2], times[2][samples / 2], times[3][samples / 2]);
    }
    return 0;
}
