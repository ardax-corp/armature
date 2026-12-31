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
    view[0] = (long)data[handle];
    return 1;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || i < 0 || i >= coil_native_len(handle)) __builtin_trap();
    return data[handle][i];
}

long coil_native_store_index(long ctx, long handle, long i, long word) {
    if (ctx != CTX || handle != out || i < 0 || i >= n) __builtin_trap();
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

int main(void) {
    for (long i = 0; i < n; ++i) {
        data[integers][i] = i % 23 - 10;
        data[left][i] = bits(a(i));
        data[right][i] = bits(b(i));
    }
    for (enabled = 0; enabled <= 1; ++enabled) {
        const long starts[] = {0, 1, 2, n - 1, n};
        for (long i = 0; i < 5; ++i) {
            int result = check(starts[i]);
            if (result) return result;
        }
    }
    return 0;
}
