// Link the nine kernels from Coil's examples/perf/vec_reduce.coil.
// The example's timing and I/O functions are outside this test.
extern long sum(long, long, long);
extern long sum_guarded(long, long, long);
extern long vmax(long, long, long);
extern long count(long, long, long, long);
extern long xor(long, long, long);
extern double dot(long, long, long, long);
extern long scale(long, long, long, double, long);
extern long map_total(long, long, long, long);
extern double dot_keep(long, long, long, long, long);

enum { n = 8192, integers = 1, left, right, out };
static long data[5][n], enabled, context;
static unsigned char bytes[n];
#ifdef TIME_PACKED
static unsigned char byte_output[n];
static float singles[5][n];
static int timing, integer_store;
#endif
#define CTX ((long)&context)

static long bits(double x) {
    union { double x; long word; } value = {.x = x};
    return value.word;
}

long coil_native_len(long handle) {
    if (handle < integers || handle > out) __builtin_trap();
    return n;
}

long coil_native_view(long handle, long writing, long *view) {
    if (!view || writing != (handle == out)) __builtin_trap();
    if (!enabled) return 0;
    view[1] = coil_native_len(handle);
#ifdef TIME_PACKED
    if (timing) {
        if (integer_store) {
            view[0] = (long)(writing ? byte_output : bytes);
            return -2;
        }
        view[0] = (long)singles[handle];
        return -3;
    }
#endif
    if (enabled == 2 && handle == integers) {
        view[0] = (long)bytes;
        return -2;
    }
    view[0] = (long)data[handle];
    return 1;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || i < 0 || i >= coil_native_len(handle)) __builtin_trap();
#ifdef TIME_PACKED
    if (timing) return integer_store ? bytes[i] : bits(singles[handle][i]);
#endif
    return data[handle][i];
}

long coil_native_store_index(long ctx, long handle, long i, long word) {
    if (ctx != CTX || handle != out || i < 0 || i >= n) __builtin_trap();
#ifdef TIME_PACKED
    if (timing) {
        // The benchmark chooses inputs whose results fit in packed storage.
        if (integer_store) byte_output[i] = (unsigned char)word;
        else {
            union { double x; long word; } value = {.word = word};
            singles[out][i] = (float)value.x;
        }
        return word;
    }
#endif
    data[out][i] = word;
    return word;
}

long coil_native_rc(long ctx, long value, long action) {
    if (ctx != CTX || action) __builtin_trap();
    return value;
}

long report_panic(long ctx, long code, long site) {
    (void)ctx;
    (void)code;
    (void)site;
    __builtin_trap();
}

static double a(long i) { return (i % 31 - 15) * 0.125; }
static double b(long i) { return (i % 5 + 1) * 0.25; }

static int check(long start) {
    long total = 0, parity = 0, matches = 0, largest = data[integers][0];
    double product = 0;
    for (long i = start; i < n; ++i) {
        long x = data[integers][i];
        total += x;
        parity ^= x;
        matches += x == 7;
        if (x > largest) largest = x;
        product += a(i) * b(i);
    }
    if (sum(CTX, integers, start) != total || sum_guarded(CTX, integers, start) != total) return 1;
    if (vmax(CTX, integers, start) != largest || count(CTX, integers, 7, start) != matches) return 2;
    if (xor(CTX, integers, start) != parity || dot(CTX, left, right, start) != product) return 3;
    if (scale(CTX, out, left, 1.5, start) != n) return 4;
    for (long i = start; i < n; ++i)
        if (data[out][i] != bits(a(i) * 1.5 + 1.0)) return 5;
    if (map_total(CTX, out, integers, start) != total) return 6;
    for (long i = start; i < n; ++i)
        if (data[out][i] != data[integers][i] * 2 + 1) return 7;
    if (dot_keep(CTX, out, left, right, start) != product) return 8;
    for (long i = start; i < n; ++i)
        if (data[out][i] != bits(a(i) * b(i))) return 9;
    return 0;
}

#if defined(TIME_STORES) || defined(TIME_BYTES) || defined(TIME_PACKED)
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

static int compare(const void *x, const void *y) {
    double a = *(const double *)x, b = *(const double *)y;
    return (a > b) - (a < b);
}

static int measure(void) {
    enum { samples = 9, calls = 201 };
#ifdef TIME_BYTES
    const char *names[] = {"sum", "count", "xor", "vmax"};
    const long granted = 2;
#else
    const char *names[] = {"scale", "map_total", "dot_keep"};
    const long granted = 1;
#endif
    puts("kernel      declined    granted   (ns/element)");
    for (size_t kernel = 0; kernel < sizeof names / sizeof names[0]; ++kernel) {
#ifdef TIME_PACKED
        integer_store = kernel == 1;
#endif
        double times[2][samples];
        double reference = 0;
        for (int sample = 0; sample <= samples; ++sample) {
            for (int j = 0; j < 2; ++j) {
                int mode = (sample + j) % 2;
                enabled = mode ? granted : 0;
                double result = 0;
                clock_t start = clock();
                for (int i = 0; i < calls; ++i) {
#ifdef TIME_BYTES
                    if (kernel == 0) result += sum(CTX, integers, i % 3);
                    else if (kernel == 1) result += count(CTX, integers, 7, i % 3);
                    else if (kernel == 2) result += xor(CTX, integers, i % 3);
                    else result += vmax(CTX, integers, i % 3);
#else
                    if (kernel == 0) result += scale(CTX, out, left, 1.5, i % 3);
                    else if (kernel == 1) result += map_total(CTX, out, integers, i % 3);
                    else result += dot_keep(CTX, out, left, right, i % 3);
#endif
                }
                clock_t end = clock();
                if (start == (clock_t)-1 || end <= start) return 10;
                if (!sample && !j) reference = result;
                if (result != reference) return 11;
#ifdef TIME_PACKED
                for (long i = 0; i < n; ++i) {
                    if (integer_store) {
                        if (byte_output[i] != bytes[i] * 2 + 1) return 12;
                    } else if (singles[out][i] != (kernel ? a(i) * b(i) : a(i) * 1.5 + 1.0))
                        return 13;
                }
#endif
                // Starts 0, 1 and 2 occur equally often. Skip the warm-up.
                if (sample) times[mode][sample - 1] =
                    1e9 * (end - start) / CLOCKS_PER_SEC / (calls * (n - 1));
            }
        }
        for (int mode = 0; mode < 2; ++mode)
            qsort(times[mode], samples, sizeof(double), compare);
        printf("%-10s %9.3f %10.3f\n", names[kernel], times[0][samples / 2], times[1][samples / 2]);
    }
    return 0;
}
#endif

int main(void) {
    for (long i = 0; i < n; ++i) {
        data[integers][i] = i % 23 - 10;
        data[left][i] = bits(a(i));
        data[right][i] = bits(b(i));
    }
    for (enabled = 0; enabled <= 2; ++enabled) {
        if (enabled == 2) {
            for (long i = 0; i < n; ++i) data[integers][i] = bytes[i] = (unsigned char)i;
        }
        const long starts[] = {0, 1, 2, n - 1, n};
        for (long i = 0; i < 5; ++i) {
            int result = check(starts[i]);
            if (result) return result;
        }
    }
#ifdef TIME_BYTES
    return measure();
#elif defined(TIME_PACKED)
    for (long i = 0; i < n; ++i) {
        bytes[i] = (unsigned char)(i % 128);
        singles[left][i] = (float)a(i);
        singles[right][i] = (float)b(i);
    }
    timing = 1;
    return measure();
#elif defined(TIME_STORES)
    // Use the same signed input for both timing modes.
    for (long i = 0; i < n; ++i) data[integers][i] = i % 23 - 10;
    return measure();
#else
    return 0;
#endif
}
