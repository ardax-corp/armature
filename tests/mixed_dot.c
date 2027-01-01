// The two handles have independent logical types, layouts and starting indices.
extern long truncated_dot(long, long, long, long);
extern double int_float_dot(long, long, long, long, long);
extern double float_int_dot(long, long, long, long, long);

enum { start = 3, end = 12, capacity = end + 2 };
static long words[2][capacity], length[2], available[2], state[2];
static unsigned char bytes[capacity];
static float singles[capacity];
static long context, views, reads, shift, panics, reason, site, first, retains, retained;
#define CTX ((long)&context)
#define ARGS CTX, (long)words[0], (long)words[1]

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

long coil_native_len(long handle) {
    if (handle == (long)words[0]) return length[0];
    if (handle == (long)words[1]) return length[1];
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    long side = views++;
    if (side > 1 || handle != (long)words[side] || store || !out) __builtin_trap();
    out[0] = state[side] == -2 ? (long)bytes :
             state[side] == -3 ? (long)singles : handle;
    out[1] = available[side];
    return state[side];
}

long coil_native_index(long ctx, long handle, long i) {
    // If either descriptor is refused, both inputs restart together.
    long side = reads % 2;
    if (ctx != CTX || handle != (long)words[side] || i < 0 || i >= length[side] ||
        i != first + reads / 2 + (side ? shift : 0)) __builtin_trap();
    ++reads;
    return words[side][i];
}

long coil_native_rc(long ctx, long value, long how) {
    if (ctx != CTX || how || retains++ || panics) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

static int check(int integer, int mask, long offset) {
    double (*run)(long, long, long, long, long) = integer ? float_int_dot : int_float_dot;
    int floating = 1 - integer;
    first = start;
    shift = offset;
    length[0] = end;
    length[1] = end + offset;
    long layouts[2];
    layouts[integer] = mask & 1 ? -2 : 1;
    layouts[floating] = mask & 2 ? -3 : 1;
    double values[capacity];
    for (long i = 0; i < capacity; ++i) {
        bytes[i] = (unsigned char)(255 - 7 * i);
        singles[i] = (float)(i - 5) * 0.7f;
        // Word layouts must preserve the sign, upper bits and F64 precision.
        words[integer][i] = mask & 1 ? bytes[i] : i - 0x100000001L;
        values[i] = (double)singles[i] + (mask & 2 ? 0.0 : 0x1p-28);
        words[floating][i] = bits(values[i]);
    }
    volatile double expected = 0.5;
    for (long i = start; i < end; ++i) {
        volatile double term = (double)words[integer][i + (integer ? offset : 0)] *
                               values[i + (floating ? offset : 0)];
        expected += term;
    }
    for (int bad = -1; bad < 6; ++bad) {
        views = reads = panics = 0;
        for (int side = 0; side < 2; ++side) {
            state[side] = layouts[side];
            available[side] = length[side];
        }
        long want_views = 2;
        if (bad >= 0) {
            int side = bad % 2;
            if (bad < 4) {
                // Declined, or packed in a format valid only on the other side.
                state[side] = bad < 2 ? 0 : side == integer ? -3 : -2;
                want_views = side + 1;
            } else {
                --available[side];
            }
        }
        // Coil's generated range guard sends negative shifts directly
        // to the scalar loop even if the starting pair is in bounds.
        if (offset < 0) want_views = 0;
        double got = run(ARGS, start, offset);
        if (bits(got) != bits(expected) || panics || views != want_views ||
            reads != (bad < 0 && offset >= 0 ? 0 : 2 * (end - start))) return bad + 2;
    }

    // The missing right element must fail at the original source location
    // after the corresponding left load, without touching either descriptor.
    views = reads = panics = 0;
    --length[1];
    if (run(ARGS, start, offset) != 0.0 || views || reads != 2 * (end - start) - 1 ||
        panics != 1 || reason != 5 || site != (integer ? 6 : 1)) return 8;
    return 0;
}

static int truncated(void) {
    shift = 0;
    first = start;
    for (int side = 0; side < 2; ++side) length[side] = available[side] = end;
    long sum = 7;
    for (long i = 0; i < end; ++i) {
        words[0][i] = bytes[i] = i + 1;
        singles[i] = (float)i - 6.75f;
        words[1][i] = bits(singles[i]);
        if (i >= start) sum += words[0][i] * (long)singles[i];
    }
    for (int mask = 0; mask < 4; ++mask) {
        state[0] = mask & 1 ? -2 : 1;
        state[1] = mask & 2 ? -3 : 1;
        views = reads = panics = retains = 0;
        if (truncated_dot(ARGS, start) != sum || views != 2 || reads ||
            panics || retains != 1 || retained != sum) return 65;
    }
    // The checked product or sum fails at the last element. The scalar
    // retry must see the accumulated prefix and reread just that pair.
    first = end - 1;
    state[0] = 1;
    state[1] = -3;
    for (long i = start; i < end; ++i) {
        words[0][i] = 1;
        words[1][i] = bits(1.0);
        singles[i] = 1;
    }
    words[0][first] = 0x7fffffffffffffffL;
    for (int factor = 1; factor <= 2; ++factor) {
        singles[first] = (float)factor;
        words[1][first] = bits(factor);
        views = reads = panics = retains = 0;
        if (truncated_dot(ARGS, start) || views != 2 || reads != 2 ||
            panics != 1 || retains || reason != 1 || site != (factor == 1 ? 13 : 12))
            return 65 + factor;
    }
    return 0;
}

int main(void) {
    for (int integer = 0; integer < 2; ++integer) {
        for (int mask = 0; mask < 4; ++mask) {
            for (long offset = -2; offset <= 2; offset += 2) {
                int failure = check(integer, mask, offset);
                if (failure) return 32 * integer + 8 * mask + failure;
            }
        }
    }
    return truncated();
}
