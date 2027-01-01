// Ordered extrema compare each computed candidate with the preceding result.
extern long min_shifted(long, long, long, long, long);
extern double max_scaled(long, long, long, double, double);
extern double min_product(long, long, long, long, double);

enum { start = 2, count = 11 };
static long words[2][count], layout[2], available[2], length[2];
static float singles[count];
static unsigned char bytes[count];
static long context, first, inputs, views, reads, retains, retained, panic, site;
#define CTX ((long)&context)
#define HANDLE(row) ((long)words[row])

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

long coil_native_len(long handle) {
    for (long row = 0; row < inputs; ++row)
        if (handle == HANDLE(row)) return length[row];
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    long row = views++;
    if (row >= inputs || handle != HANDLE(row) || store || !out || reads) __builtin_trap();
    if (layout[row]) {
        out[0] = layout[row] == -2 ? (long)bytes : layout[row] == -3 ? (long)singles : handle;
        out[1] = available[row];
    }
    return layout[row];
}

long coil_native_index(long ctx, long handle, long i) {
    long row = reads % inputs;
    if (ctx != CTX || panic || handle != HANDLE(row) || i < 0 || i >= length[row] ||
        i != first + reads / inputs) __builtin_trap();
    ++reads;
    return words[row][i];
}

long coil_native_rc(long ctx, long value, long how) {
    if (ctx != CTX || panic || how || retains++) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panic || retains || !code) __builtin_trap();
    panic = code;
    site = location;
    return 0;
}

static void reset(long left, long right) {
    views = reads = retains = panic = 0;
    first = start;
    inputs = right ? 2 : 1;
    layout[0] = left;
    layout[1] = right;
    length[0] = length[1] = available[0] = available[1] = count;
}

static int shifted(void) {
    for (int mode = 0; mode < 4; ++mode) {
        reset(mode == 0 ? 1 : mode == 1 ? -2 : 0, 0);
        if (mode == 3) {
            layout[0] = -2;
            --available[0];
        }
        long best = 123;
        for (long i = 0; i < count; ++i) {
            bytes[i] = (unsigned char)(255 - i * 23);
            words[0][i] = mode ? bytes[i] : i == start ? 0x100000001L : -i;
            if (i >= start && words[0][i] - 17 < best) best = words[0][i] - 17;
        }
        if (min_shifted(CTX, HANDLE(0), start, 123, -17) != best || panic || views != 1 ||
            retains != 1 || retained != best || reads != (mode < 2 ? 0 : count - start)) return 1;
    }
    // A later candidate must still be computed after finding the minimum.
    for (long i = start; i < count; ++i) words[0][i] = i;
    for (long lane = start; lane < count; ++lane) {
        reset(1, 0);
        first = lane;
        words[0][lane] = __LONG_MAX__;
        if (min_shifted(CTX, HANDLE(0), start, -7, 1) || views != 1 || reads != 1 ||
            retains || panic != 1 || site != 1) return 2;
        words[0][lane] = lane;
    }
    return 0;
}

static int floating(void) {
    const double nan = __builtin_nan("0x123");
    const double values[count] = {77, -99, 0.0, nan, -0.0, 2.25, -1.0, 4.75, nan, 1.0, -3.5};
    for (long i = 0; i < count; ++i) {
        singles[i] = (float)values[i];
        bytes[i] = (unsigned char)(1 + i);
    }
    for (int variant = 0; variant < 3; ++variant) {
        // A tied zero replaces the earlier zero only for max_scaled (>=).
        long end = variant == 0 ? start + 3 : count;
        double seed = variant == 2 ? nan : 0.0;
        double high = seed, low = seed;
        for (long i = start; i < end; ++i) {
            double x = values[i] * 2.0, y = bytes[i] * values[i];
            if (x >= high) high = x;
            if (y < low) low = y;
        }
        for (long i = 0; i < count; ++i) words[0][i] = bits(values[i]);
        for (int mode = 0; mode < 3; ++mode) {
            reset(mode == 0 ? 1 : mode == 1 ? -3 : 0, 0);
            length[0] = end;
            double got = max_scaled(CTX, HANDLE(0), start, seed, 2.0);
            if (bits(got) != bits(high) || views != 1 || retains || panic ||
                reads != (mode == 2 ? end - start : 0)) return 3;
        }
        for (long i = 0; i < count; ++i) {
            words[0][i] = bytes[i];
            words[1][i] = bits(values[i]);
        }
        for (int mode = 0; mode < 6; ++mode) {
            reset(mode & 1 ? -2 : 1, mode & 2 ? -3 : 1);
            length[0] = length[1] = end;
            if (mode == 4) layout[1] = 0;
            if (mode == 5) available[1] = end - 1;
            double got = min_product(CTX, HANDLE(0), HANDLE(1), start, seed);
            if (bits(got) != bits(low) || views != 2 || retains || panic ||
                reads != (mode >= 4 ? 2 * (end - start) : 0)) return 4;
        }
    }
    reset(1, 1);
    --length[1];
    if (min_product(CTX, HANDLE(0), HANDLE(1), start, 0.0) != 0.0 || views || retains ||
        reads != 2 * (count - start) - 1 || panic != 5 || site != 6) return 5;
    return 0;
}

int main(void) {
    reset(1, 0);
    if (min_shifted(CTX, HANDLE(0), count, 17, 2) != 17 || views || reads ||
        panic || retains != 1 || retained != 17) return 6;
    reset(-3, 0);
    if (bits(max_scaled(CTX, HANDLE(0), count, -0.0, 2.0)) != bits(-0.0) ||
        views || reads || retains || panic) return 7;
    int failure = shifted();
    return failure ? failure : floating();
}
