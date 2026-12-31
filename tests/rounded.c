// Coil carries float32 in a double. Check each rounding point independently
// of the physical vector storage and whether the view can be used.
extern double singles_dot(long, long, long, long);
extern double singles_scaled(long, long, long, double);
extern double singles_product(long, long, long, double);

enum { count = 13, start = 3 };
static long data[2][count], layout[2];
static float packed[2][count];
static long context, inputs, views, reads;
#define CTX ((long)&context)
#define LEFT ((long)data[0])
#define RIGHT ((long)data[1])

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

static void put(long side, long i, double value) {
    data[side][i] = bits(value);
    packed[side][i] = (float)value;
}

long coil_native_len(long handle) {
    if (handle != LEFT && (inputs != 2 || handle != RIGHT)) __builtin_trap();
    return count;
}

long coil_native_view(long handle, long store, long *out) {
    long v = views++;
    if (store || !out || v >= inputs || handle != (long)data[v]) __builtin_trap();
    if (layout[v]) {
        out[0] = layout[v] == -3 ? (long)packed[v] : handle;
        out[1] = count;
    }
    return layout[v];
}

long coil_native_index(long ctx, long handle, long i) {
    long v = reads % inputs;
    if (ctx != CTX || handle != (long)data[v] || i != start + reads / inputs || i >= count)
        __builtin_trap();
    ++reads;
    return layout[v] == -3 ? bits(packed[v][i]) : data[v][i];
}

long report_panic(long ctx, long code, long site) {
    (void)ctx;
    (void)code;
    (void)site;
    __builtin_trap();
}

static void reset(long n, long left, long right) {
    inputs = n;
    layout[0] = left;
    layout[1] = right;
    views = reads = 0;
}

// A volatile float forces a separately rounded term before the update,
// even with contraction enabled on the host compiler.
static int check(double scale, double shift) {
    volatile float dot = 0, sum = 0, product = 1;
    for (long i = start; i < count; ++i) {
        float x = packed[0][i], y = packed[1][i];
        volatile float pair = x * y, scaled = x * (float)scale, shifted = x + (float)shift;
        dot += pair;
        sum += scaled;
        product *= shifted;
    }

    const long states[] = {1, -3, 0};
    for (long a = 0; a < 3; ++a) {
        long left = states[a];
        for (long b = 0; b < 3; ++b) {
            long right = states[b];
            reset(2, left, right);
            if (bits(singles_dot(CTX, LEFT, RIGHT, start)) != bits(dot) ||
                views != (left ? 2 : 1) || reads != (left && right ? 0 : 2 * (count - start)))
                return 1;
        }
        reset(1, left, 0);
        if (bits(singles_scaled(CTX, LEFT, start, scale)) != bits(sum) ||
            views != 1 || reads != (left ? 0 : count - start)) return 2;
        reset(1, left, 0);
        if (bits(singles_product(CTX, LEFT, start, shift)) != bits(product) ||
            views != 1 || reads != (left ? 0 : count - start)) return 3;
    }
    return 0;
}

int main(void) {
    for (long i = 0; i < count; ++i) {
        put(0, i, i < start ? 19 : 0);
        put(1, i, 1);
    }
    // A sub-half-ulp perturbation would change the rounded product if
    // either operand or the scale were used at word precision.
    double extra = 1.0 + 0x1.8p-25;
    put(0, start, extra);
    put(1, start, 1.5);
    int rc = check(1.5, 1.0);
    if (rc) return rc;
    put(0, start, 1.5);
    put(1, start, extra);
    rc = check(extra, 1.0);
    if (rc) return 3 + rc;

    // Opposite products round to -1 and 1. Fusing the second multiply
    // with the addition would leave -2^-26 instead of zero.
    put(0, start, -(1.0 + 0x1p-13));
    put(0, start + 1, 1.0 + 0x1p-13);
    put(1, start, 1.0 - 0x1p-13);
    put(1, start + 1, 1.0 - 0x1p-13);
    rc = check(1.0 - 0x1p-13, 1.0);
    if (rc) return 6 + rc;

    // Rounding only the final sum would give 2 instead of 1.
    put(0, start, 0x1p24);
    put(0, start + 1, 1);
    put(0, start + 2, -0x1p24);
    put(0, start + 3, 1);
    put(1, start, 1);
    put(1, start + 1, 1);
    rc = check(1, 0);
    if (rc) return 9 + rc;

    for (long i = start; i < count; ++i) {
        put(0, i, (i - 1) * 0.17);
        put(1, i, (7 - i) * 0.7);
    }
    rc = check(-0.3, 0.1);
    if (rc) return 12 + rc;

    reset(2, 1, -3);
    if (bits(singles_dot(CTX, LEFT, RIGHT, count)) != bits(0.0) ||
        bits(singles_scaled(CTX, LEFT, count, 3)) != bits(0.0) ||
        bits(singles_product(CTX, LEFT, count, 3)) != bits(1.0) || views || reads)
        return 16;
    return 0;
}
