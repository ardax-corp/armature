// Each mapped operation must agree with the scalar tail at the same index.
extern double lane_affine(long, long, long, double, double);
extern long lane_ineg(long, long, long);
extern double lane_fneg(long, long, long);
extern long lane_f2i(long, long, long);
extern double lane_i2f(long, long, long);

enum { count = 13 };
static long data[count], context, layout, available;
static float packed[count];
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
        out[0] = layout == -3 ? (long)packed : HANDLE;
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

enum { start = 2 };
#define ARGS CTX, HANDLE, start

static int floating(double got, double expected, long indexed) {
    return bits(got) == bits(expected) && !retains && !panics && views == 1 && reads == indexed;
}

static void put(long i, double value) {
    data[i] = bits(value);
    packed[i] = (float)value;
}

int main(void) {
    const long max = 0x7fffffffffffffffL, min = -max - 1;
    // The product rounds before adding shift. A fused multiply-add
    // leaves a nonzero residual even when the input came from F32.
    const double x = 1.0 + 0x1p-23, scale = 1.0 - 0x1p-31;
    const double shift = -(x - 0x1p-31);
    for (long i = 0; i < count; ++i) put(i, i < start ? -8.0 : x);
    for (long mode = 0; mode < 4; ++mode) {
        long state = mode == 0 ? 1 : mode == 1 ? 0 : -3;
        long length = mode == 3 ? count - 1 : count;
        long indexed = mode & 1 ? count - start : 0;
        reset(state, length, start);
        if (!floating(lane_affine(ARGS, scale, shift), 0.0, indexed)) return 1;
        reset(state, length, start);
        if (!floating(lane_fneg(ARGS), -(count - start) * x, indexed)) return 2;
    }

    // Round each conversion and accumulation in order. Regrouping
    // these four terms can recover the unit lost next to 2^54.
    for (long i = 0; i < count; ++i) data[i] = i < start ? max : 0;
    data[start] = 1L << 54;
    data[start + 1] = 1;
    data[start + 2] = -(1L << 54);
    data[start + 3] = 1;
    for (long mode = 0; mode < 3; ++mode) {
        long indexed = mode ? count - start : 0;
        reset(mode == 0 ? 1 : mode == 1 ? 0 : -3, count, start);
        if (!floating(lane_i2f(ARGS), 1.0, indexed)) return 3;
        reset(mode == 0 ? 1 : mode == 1 ? 0 : -3, count, start);
        if (!success(lane_ineg(ARGS), -2, indexed)) return 4;
    }
    for (long i = start; i < count; ++i) data[i] = 1;
    for (long lane = start; lane < count; ++lane) {
        data[lane] = min;
        reset(1, count, lane);
        if (!failed(lane_ineg(ARGS), 1, 3)) return 5;
        if (lane >= start + 2) {
            data[lane] = max;
            reset(1, count, lane);
            if (!failed(lane_ineg(ARGS), 1, 4)) return 6;
        }
        data[lane] = 1;
    }

    // F2I clamps before accumulation. Isolate each exceptional value
    // so the test itself never converts an out-of-range double in C.
    const double inf = __builtin_inf();
    const double inputs[] = {__builtin_nan(""), inf, -inf, 0x1p63, -0x1p64, -3.75, 4.875};
    const long expected[] = {0, max, min, max, min, -3, 4};
    for (long i = 0; i < count; ++i) put(i, i < start ? inf : 0);
    for (long k = 0; k < (long)(sizeof inputs / sizeof *inputs); ++k) {
        put(start + 1, inputs[k]);
        for (long state = 1; state >= -3; state -= 4) {
            reset(state, count, start);
            if (!success(lane_f2i(ARGS), expected[k], 0)) return 7;
            reset(state, count - 1, start);
            if (!success(lane_f2i(ARGS), expected[k], count - start)) return 8;
        }
    }
    put(start, 1.0);
    put(start + 1, inf);
    for (long state = 1; state >= -3; state -= 4) {
        reset(state, count, start + 1);
        if (!failed(lane_f2i(ARGS), 1, 9)) return 9;
    }
    return 0;
}
