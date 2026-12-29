#define _POSIX_C_SOURCE 200809L
#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>
#ifdef COIL_RUNTIME
#include "fib.h"
#else
extern int64_t fib(int64_t);
#endif

static int64_t nanos(clockid_t clock) {
    struct timespec ts;
    if (clock_gettime(clock, &ts)) abort();
    return (int64_t)ts.tv_sec * 1000000000 + ts.tv_nsec;
}

int main(void) {
#ifdef COIL_RUNTIME
    coil_runtime *runtime = coil_runtime_new();
    if (!runtime) return 1;
#endif
    int64_t a = 0, b = 1;
    for (int i = 0; i <= 16; ++i) {
        if (fib(i) != a) return 2;
        int64_t t = a + b;
        a = b;
        b = t;
    }
    if (fib(32) != 2178309) return 3;
    int64_t wall = nanos(CLOCK_MONOTONIC);
    int64_t cpu = nanos(CLOCK_PROCESS_CPUTIME_ID);
    int64_t sum = 0;
    for (int i = 0; i < 5; ++i) sum += fib(32);
    cpu = nanos(CLOCK_PROCESS_CPUTIME_ID) - cpu;
    wall = nanos(CLOCK_MONOTONIC) - wall;
    if (sum != 5 * 2178309) return 4;
    printf("%" PRId64 " %" PRId64 "\n", wall / 5, cpu / 5);
#ifdef COIL_RUNTIME
    coil_runtime_free(runtime);
#endif
}
