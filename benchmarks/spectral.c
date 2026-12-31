// Host harness for times_a and times_at from Coil's examples/perf/nbody.coil.
// Link with -lm. Pass --scalar to decline every contiguous read view.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern long times_a(long ctx, long input, long out);
extern long times_at(long ctx, long input, long out);

enum { n = 250, rounds = 10 };
static double u[n], v[n], tmp[n];
static long context[1];
static int scalar;
static long views, reads;
#define CTX ((long)context)

_Static_assert(sizeof(long) == sizeof(double), "requires 64-bit words");

long coil_native_len(long handle) {
    if (handle != (long)u && handle != (long)v && handle != (long)tmp) abort();
    return n;
}

long coil_native_view(long handle, long store, long *out) {
    if (store || !out) abort();
    ++views;
    if (scalar) return 0;
    out[0] = handle;
    out[1] = coil_native_len(handle);
    return 1;
}

long coil_native_index(long ctx, long handle, long index) {
    if (ctx != CTX || index < 0 || index >= coil_native_len(handle)) abort();
    ++reads;
    long word;
    memcpy(&word, (double *)handle + index, sizeof word);
    return word;
}

long coil_native_store_index(long ctx, long handle, long index, long word) {
    if (ctx != CTX || index < 0 || index >= coil_native_len(handle)) abort();
    memcpy((double *)handle + index, &word, sizeof word);
    return 0;
}

long report_panic(long ctx, long reason, long site) {
    if (ctx != CTX) abort();
    fprintf(stderr, "spectral norm panic %ld at site %ld\n", reason, site);
    exit(EXIT_FAILURE);
}

static void at_a_u(double *input, double *out) {
    if (times_a(CTX, (long)input, (long)tmp) ||
        times_at(CTX, (long)tmp, (long)out)) abort();
}

int main(int argc, char **argv) {
    if (argc == 2 && !strcmp(argv[1], "--scalar")) scalar = 1;
    else if (argc != 1) return EXIT_FAILURE;

    for (int i = 0; i < n; ++i) u[i] = 1.0;
    for (int i = 0; i < rounds; ++i) {
        at_a_u(u, v);
        at_a_u(v, u);
    }
    // Four matrix passes per round, with one reduction per row.
    const long rows = 4L * rounds * n;
    if (views != rows || reads != (scalar ? rows * n : 0)) {
        fprintf(stderr, "unexpected access counts: %ld views and %ld indexed reads\n", views, reads);
        return EXIT_FAILURE;
    }
    double vbv = 0.0, vv = 0.0;
    for (int i = 0; i < n; ++i) {
        vbv += u[i] * v[i];
        vv += v[i] * v[i];
    }
    // Coil prints the scaled norm truncated to an integer. Check the
    // interval before converting so NaN and overflow fail cleanly.
    double scaled = sqrt(vbv / vv) * 1e9;
    if (!(scaled >= 1274223866.0 && scaled < 1274223867.0)) {
        fprintf(stderr, "unexpected scaled spectral norm %.17g\n", scaled);
        return EXIT_FAILURE;
    }
    printf("%ld\n", (long)scaled);
    return EXIT_SUCCESS;
}
