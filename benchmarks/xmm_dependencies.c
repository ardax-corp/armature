// x86-64, GCC or Clang. Each iteration has independent inputs, but legacy
// scalar SSE instructions merge the old destination's upper bits. Reuse the
// division result register to expose any dependency on the previous iteration.
#define _POSIX_C_SOURCE 200809L
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

enum { ITERATIONS = 2000000, SAMPLES = 7 };

static uint64_t now(void) {
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t)) abort();
    return (uint64_t)t.tv_sec * 1000000000 + t.tv_nsec;
}

// Early clobbers keep the counter and result separate from the inputs,
// which remain live across the back edge inside the assembly block.
#define LOOP(clear, op, constraint, input)                      \
    __asm__ volatile(                                           \
        "movaps %3, %0\n\t"                                     \
        "1:\n\t" clear                                          \
        op " %2, %0\n\t"                                        \
        "divsd %3, %0\n\t"                                      \
        "dec %1\n\t"                                            \
        "jnz 1b"                                                \
        : "=&x"(result), "+&r"(count)                           \
        : constraint(input), "x"(2.0) : "cc")

#define DEFINE_PAIR(op, constraint, input)                       \
    static double op(int clear) {                                \
        int count = ITERATIONS;                                  \
        double result;                                           \
        if (clear) {                                             \
            LOOP("xorps %0, %0\n\t", #op, constraint, input);     \
        } else {                                                 \
            LOOP("", #op, constraint, input);                     \
        }                                                        \
        if (count) abort();                                      \
        return result;                                           \
    }

DEFINE_PAIR(cvtsi2sd, "r", (int64_t)17)
DEFINE_PAIR(cvtss2sd, "x", 15.5f)
DEFINE_PAIR(sqrtsd, "x", 49.0)

static void bench(const char *name, double (*run)(int), double expected) {
    uint64_t best[2] = {UINT64_MAX, UINT64_MAX};
    for (int i = 0; i <= SAMPLES; i++) {
        for (int j = 0; j < 2; j++) {
            int clear = (i + j) % 2;
            uint64_t start = now();
            double result = run(clear);
            uint64_t elapsed = now() - start;
            if (result != expected) abort();
            if (i && elapsed < best[clear]) best[clear] = elapsed;
        }
    }
    printf("%-10s %10.3f %10.3f\n", name,
           (double)best[0] / ITERATIONS, (double)best[1] / ITERATIONS);
}

int main(void) {
    printf("Best of %d runs, ns/iteration including DIVSD\n", SAMPLES);
    printf("%-10s %10s %10s\n", "operation", "plain", "xorps");
    bench("cvtsi2sd", cvtsi2sd, 8.5);
    bench("cvtss2sd", cvtss2sd, 7.75);
    bench("sqrtsd", sqrtsd, 3.5);
    return 0;
}
