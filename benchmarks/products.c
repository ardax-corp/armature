// Linux x86-64 or AArch64. Link with the host object from examples/vector.coil.
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#include <string.h>

typedef void *kernel(void *, const void *, const void *);
extern kernel mul8_scalar, mul8_packed, mul16_scalar, mul16_packed;
extern kernel mul32_scalar, mul32_packed, mul64_scalar, mul64_packed;

extern kernel shl8_scalar, shl8, shru8_scalar, shru8, shrs8_scalar, shrs8;
extern kernel shift_sum8_scalar, shift_sum8;
extern kernel shl16_scalar, shl16, shru16_scalar, shru16, shrs16_scalar, shrs16;
extern kernel shift_sum16_scalar, shift_sum16;

enum { iterations = 3000000, samples = 7 };

static double measure(kernel *operation) {
    _Alignas(16) uint64_t x[] = {0x1122334455667789ULL, 0xabcdef0123456789ULL};
    _Alignas(16) const uint64_t y[] = {0x9375111517192325ULL, 0x792123456789abcdULL};
    clock_t start = clock();
    // Reuse the output to measure dependency latency, including call overhead.
    for (unsigned i = 0; i < iterations; ++i) operation(x, x, y);
    clock_t end = clock();
    if (start == (clock_t)-1 || end == (clock_t)-1) exit(EXIT_FAILURE);
    return (double)(end - start) * 1e9 / CLOCKS_PER_SEC / iterations;
}

static int compare(const void *lhs, const void *rhs) {
    double a = *(const double *)lhs, b = *(const double *)rhs;
    return (a > b) - (a < b);
}

int main(int argc, char **argv) {
    kernel *products[][2] = {{mul8_scalar, mul8_packed}, {mul16_scalar, mul16_packed},
                          {mul32_scalar, mul32_packed}, {mul64_scalar, mul64_packed}};
    kernel *shifts[][2] = {{shl8_scalar, shl8}, {shru8_scalar, shru8},
                            {shrs8_scalar, shrs8}, {shift_sum8_scalar, shift_sum8},
                            {shl16_scalar, shl16}, {shru16_scalar, shru16},
                            {shrs16_scalar, shrs16}, {shift_sum16_scalar, shift_sum16}};
    const char *names[] = {"shl8", "shru8", "shrs8", "shift_sum8",
                           "shl16", "shru16", "shrs16", "shift_sum16"};
    int shift = argc == 2 && !strcmp(argv[1], "--shifts");
    if (argc != 1 && !shift) return EXIT_FAILURE;
    kernel *(*cases)[2] = shift ? shifts : products;
    puts(shift ? "      shift   scalar ns   auto ns" : "lane bits   scalar ns   packed ns");
    size_t count = shift ? sizeof shifts / sizeof shifts[0] : sizeof products / sizeof products[0];
    for (unsigned i = 0; i < count; ++i) {
        double times[2][samples];
        for (unsigned j = 0; j < samples; ++j) {
            for (unsigned k = 0; k < 2; ++k) {
                unsigned mode = (j + k) % 2;
                times[mode][j] = measure(cases[i][mode]);
            }
        }
        for (unsigned k = 0; k < 2; ++k)
            qsort(times[k], samples, sizeof(double), compare);
        if (shift) printf("%11s", names[i]);
        else printf("%9u", 8u << i);
        printf(" %11.2f %11.2f\n", times[0][samples / 2], times[1][samples / 2]);
    }
    return 0;
}
