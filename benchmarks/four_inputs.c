// Compare the scalar continuation, word views and all-packed views of
// the same generated function. Time only calls, then verify the output.
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

extern long four_total(long, long, long, long, long, long, long);

enum { capacity = 65536, samples = 7 };
enum layout { scalar, words, packed };
static long data[5][capacity], length;
static unsigned char a[capacity], d[capacity];
static float b[capacity], c[capacity], dst[capacity];
static enum layout layout;

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

long coil_native_len(long handle) {
    (void)handle;
    return length;
}

long coil_native_view(long handle, long store, long *out) {
    if (layout == scalar) return 0;
    out[1] = length;
    if (layout == words) {
        out[0] = handle;
        return 1;
    }
    if (store) out[0] = (long)dst;
    else if (handle == (long)data[0]) out[0] = (long)a;
    else if (handle == (long)data[1]) out[0] = (long)b;
    else if (handle == (long)data[2]) out[0] = (long)c;
    else out[0] = (long)d;
    return handle == (long)data[0] || handle == (long)data[3] ? -2 : -3;
}

long coil_native_index(long ctx, long handle, long i) {
    (void)ctx;
    return ((long *)handle)[i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    (void)ctx;
    return ((long *)handle)[i] = value;
}

long coil_native_rc(long ctx, long value, long action) {
    (void)ctx;
    (void)value;
    (void)action;
    return 0;
}

long report_panic(long ctx, long code, long site) {
    (void)ctx;
    (void)code;
    (void)site;
    abort();
}

static double measure(enum layout mode, long expected) {
    layout = mode;
    long calls = 2000000 / (length + 4);
    for (long i = 0; i < length; ++i) {
        data[4][i] = bits(-999.0);
        dst[i] = -999.0f;
    }
    clock_t begin = clock();
    for (long j = 0; j < calls; ++j) {
        long sum = four_total(0, (long)data[4], (long)data[0], (long)data[1],
                              (long)data[2], (long)data[3], 0);
        if (sum != expected) abort();
    }
    clock_t end = clock();
    if (begin == (clock_t)-1 || end == (clock_t)-1) abort();
    for (long i = 0; i < length; ++i) {
        long actual = mode == packed ? bits(dst[i]) : data[4][i];
        if (actual != bits((double)a[i] - b[i])) abort();
    }
    return (double)(end - begin) * 1e9 / CLOCKS_PER_SEC / calls;
}

static int compare(const void *lhs, const void *rhs) {
    double x = *(const double *)lhs, y = *(const double *)rhs;
    return (x > y) - (x < y);
}

int main(void) {
    puts("elements     scalar      words     packed  (median ns/call)");
    for (length = 1; length <= capacity; length *= 16) {
        long expected = 7;
        for (long i = 0; i < length; ++i) {
            data[0][i] = a[i] = i % 251;
            data[1][i] = bits(b[i] = (i % 127) * 0.5f);
            data[2][i] = bits(c[i] = (i % 61) * 0.75f);
            data[3][i] = d[i] = i % 239;
            expected += (long)c[i] + d[i];
        }
        double times[3][samples];
        for (int j = 0; j < samples; ++j) {
            for (int k = 0; k < 3; ++k) {
                int mode = (j + k) % 3;
                times[mode][j] = measure(mode, expected);
            }
        }
        printf("%8ld", length);
        for (int k = 0; k < 3; ++k) {
            qsort(times[k], samples, sizeof(double), compare);
            printf(" %10.1f", times[k][samples / 2]);
        }
        puts("");
    }
    return 0;
}
