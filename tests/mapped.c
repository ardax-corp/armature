// A successful word or packed view bypasses indexed reads. A failing
// integer operation must resume the scalar loop at the uncommitted lane.
extern long weighted_sum(long, long, long, long);
extern double weighted_float(long, long, double);
extern long divided(long, long, long);
extern long shifted_product(long, long, long);
extern long scaled_halves(long, long);
extern double triangular(long, long, long);

enum { count = 13 };
static long data[count], context, layout, available;
static float packed[count];
static unsigned char bytes[count];
static long views, reads, next, panics, reason, location, retains, retained;
#define CTX ((long)&context)
#define HANDLE ((long)data)

long coil_native_len(long handle) {
    if (handle != HANDLE) __builtin_trap();
    return count;
}

long coil_native_view(long handle, long store, long *out) {
    if (handle != HANDLE || store || !out || views++) __builtin_trap();
    if (layout) {
        out[0] = layout == -3 ? (long)packed : layout == -2 ? (long)bytes : HANDLE;
        out[1] = available;
    }
    return layout;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || handle != HANDLE || i < 0 || i >= count || i != next++)
        __builtin_trap();
    ++reads;
    return data[i];
}

long coil_native_rc(long ctx, long result, long how) {
    if (ctx != CTX || how || panics || retains++) __builtin_trap();
    retained = result;
    return 0;
}

long report_panic(long ctx, long code, long site) {
    location = site;
    if (ctx != CTX || panics++ || retains) __builtin_trap();
    reason = code;
    return 0;
}

static void reset(long state, long length, long first_read) {
    layout = state;
    available = length;
    next = first_read;
    views = reads = panics = retains = 0;
}

static int success(long got, long expected, long indexed) {
    return got == expected && retains == 1 && retained == expected &&
           !panics && views == 1 && reads == indexed;
}

static int failed(long got, long cause, long site) {
    return !got && !retains && panics == 1 && reason == cause && location == site &&
           views == 1 && reads == 1;
}

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

static int check_triangle(long bias, long use_view) {
    volatile double sum = 0.0;
    for (long i = 0; i < count; ++i) {
        long n = i + bias;
        volatile double term = (double)packed[i] * (double)(n * (n + 1) / 2);
        sum += term;
    }
    for (long state = 1; state >= -3; state -= 4) {
        reset(state, count, 0);
        if (bits(triangular(CTX, HANDLE, bias)) != bits(sum) ||
            views != use_view || reads != (use_view ? 0 : count) || panics || retains)
            return 1;
    }
    return 0;
}

int main(void) {
    long sum = 7, product = 1, quotient = 0;
    for (long i = 0; i < count; ++i) {
        data[i] = 2 + i % 3;
        if (i >= 3) sum += data[i] * (i - 5);
        product *= data[i] - 1;
        quotient += -29 / data[i];
    }
    // A view that covers the slice's length but misses its last index
    // must fall back before committing any prefix.
    for (int mode = 0; mode < 3; ++mode) {
        long state = mode != 0, length = mode == 1 ? count - 1 : count;
        long indexed = mode != 2;
        reset(state, length, 3);
        if (!success(weighted_sum(CTX, HANDLE, 3, -5), sum, indexed * (count - 3))) return 1;
        reset(state, length, 0);
        if (!success(shifted_product(CTX, HANDLE, 1), product, indexed * count)) return 2;
        reset(state, length, 0);
        if (!success(divided(CTX, HANDLE, -29), quotient, indexed * count)) return 3;
    }

    // Byte divisors are unsigned. Zero still resumes at the exact lane.
    long total = 0;
    for (long i = 0; i < count; ++i) {
        bytes[i] = (unsigned char)(255 - i);
        data[i] = bytes[i];
        total += 1024 / data[i];
    }
    reset(-2, count, 0);
    if (!success(divided(CTX, HANDLE, 1024), total, 0)) return 17;
    for (long i = 0; i < count; ++i) {
        bytes[i] = data[i] = 0;
        reset(-2, count, i);
        if (!failed(divided(CTX, HANDLE, 1024), 2, 8)) return 18;
        data[i] = bytes[i] = (unsigned char)(255 - i);
    }

    volatile double sum64 = 0.5;
    for (long i = 0; i < count; ++i) {
        packed[i] = i % 3 == 0 ? 1.1f : i % 3 == 1 ? -0.75f : 0.1f;
        data[i] = bits(packed[i]);
        volatile double term = ((double)packed[i] - i) * -0.7;
        sum64 += term;
    }
    for (long state = 1; state >= -3; state -= 4) {
        for (long missing = 0; missing <= 1; ++missing) {
            reset(state, count - missing, 0);
            if (bits(weighted_float(CTX, HANDLE, -0.7)) != bits(sum64) ||
                views != 1 || reads != missing * count || panics || retains) return 4;
        }
    }

    const long max = 0x7fffffffffffffffL, min = -max - 1;
    // The guard checks the bias before requesting either kind of view.
    if (check_triangle(0, 1) || check_triangle((1L << 29) - 1, 1)) return 10;
    if (check_triangle(-7, 0) || check_triangle(1L << 29, 0)) return 11;
    // At MAX the increment of (i + bias) fails in the first iteration.
    reset(1, count, 0);
    if (bits(triangular(CTX, HANDLE, max)) || views || reads != 1 || retains ||
        panics != 1 || reason != 1 || location != 17) return 12;
    // n * (n + 1) first exceeds MAX at n = 3037000500, two lanes in.
    reset(1, count, 0);
    if (bits(triangular(CTX, HANDLE, 3037000498L)) || views || reads != 3 || retains ||
        panics != 1 || reason != 1 || location != 18) return 13;

    // Signed division by two truncates negative odd values toward zero.
    // The following multiplication and accumulation still need guards.
    long scaled = 0;
    for (long i = 0; i < count; ++i) {
        data[i] = 2 * i - 17;
        scaled += (data[i] / 2) * 3;
    }
    reset(1, count, 0);
    if (!success(scaled_halves(CTX, HANDLE), scaled, 0)) return 14;
    data[5] = min;
    reset(1, count, 5);
    if (!failed(scaled_halves(CTX, HANDLE), 1, 23)) return 15;
    data[4] = min / 2;
    data[5] = min / 2;
    reset(1, count, 5);
    if (!failed(scaled_halves(CTX, HANDLE), 1, 24)) return 16;

    for (long lane = 3; lane < count; ++lane) {
        for (long i = 0; i < count; ++i) data[i] = 2;
        data[lane] = 0;
        reset(1, count, lane);
        if (!failed(divided(CTX, HANDLE, 11), 2, 8)) return 5;
        data[lane] = max;
        reset(1, count, lane);
        if (!failed(weighted_sum(CTX, HANDLE, 3, 1), 1, 2)) return 6;
        reset(1, count, lane);
        if (!failed(shifted_product(CTX, HANDLE, 0), 1, 13)) return 7;
        // A subtraction failure must be attributed to the term rather
        // than the following multiplication of the accumulator.
        data[lane] = min;
        reset(1, count, lane);
        if (!failed(shifted_product(CTX, HANDLE, 1), 1, 12)) return 9;
        // Every preceding quotient is one, so only MIN / -1 overflows.
        for (long i = 0; i < count; ++i) data[i] = min;
        data[lane] = -1;
        reset(1, count, lane);
        if (!failed(divided(CTX, HANDLE, min), 1, 8)) return 8;
    }
    return 0;
}
