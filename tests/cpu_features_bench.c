// Time each loop from testing/cpu_features.coil as baseline and tuned code.
// Prints: name, baseline ns per element, tuned ns per element.
#include <stdint.h>
#include <stdio.h>
#include <time.h>

#define LOOPS(X) X(popcount) X(clz) X(ctz) X(swap) X(max) X(mask) X(hash) X(shift)
#define DECLARE(name) int64_t base_##name(const int64_t *, int64_t), tuned_##name(const int64_t *, int64_t);
LOOPS(DECLARE)
typedef int64_t (*Loop)(const int64_t *, int64_t);
enum { COUNT = 2048, CALLS = 200, ROUNDS = 41 };
static int64_t data[COUNT];
static volatile int64_t sink;

static double once(Loop f) {
    struct timespec a, b;
    clock_gettime(CLOCK_MONOTONIC, &a);
    for (int i = 0; i < CALLS; i++) sink = f(data, COUNT);
    clock_gettime(CLOCK_MONOTONIC, &b);
    return ((double)(b.tv_sec - a.tv_sec) * 1e9 + (double)(b.tv_nsec - a.tv_nsec)) / CALLS / COUNT;
}

static void compare(const char *name, Loop base, Loop tuned) {
    double best[2] = {1e9, 1e9};
    // Alternate, so that a change of clock speed affects both.
    for (int i = 0; i < ROUNDS; i++) {
        double x = once(base), y = once(tuned);
        if (x < best[0]) best[0] = x;
        if (y < best[1]) best[1] = y;
    }
    printf("%s %.3f %.3f\n", name, best[0], best[1]);
}

int main(void) {
    uint64_t state = 1;
    for (int i = 0; i < COUNT; i++) {
        state = state * 6364136223846793005u + 1442695040888963407u;
        data[i] = (int64_t)((state ^ state >> 29) >> (state >> 58));
    }
    for (int i = 0; i < COUNT; i += 97) data[i] = 0;
#define COMPARE(name) compare(#name, base_##name, tuned_##name);
    LOOPS(COMPARE)
    return 0;
}
