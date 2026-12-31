// The scalar continuation retries only the comparison whose increment
// overflowed. Both inputs must resume at that same absolute index.
typedef long counter(long, long, long, long, long);
extern counter count_int_eq, count_int_ne, count_int_lt, count_int_le, count_int_gt, count_int_ge;
extern counter count_float_eq, count_float_ne, count_float_lt, count_float_le, count_float_gt, count_float_ge;

enum { length = 12, start = 2 };
static long data[2][length], layout[2], context;
static unsigned char bytes[length];
static long key = -1, available = length;
static float packed[2][length];
static long inputs, views, reads, first, retains, retained, panics, reason, site;
#define CTX ((long)&context)
#define LEFT ((long)data[0])
#define RIGHT ((long)data[1])

static long vector(long handle) {
    if (handle == LEFT) return 0;
    if (inputs == 2 && handle == RIGHT) return 1;
    __builtin_trap();
}

long coil_native_len(long handle) {
    vector(handle);
    return length;
}

long coil_native_view(long handle, long store, long *out) {
    long v = vector(handle);
    if (store || !out || views++ != v) __builtin_trap();
    if (layout[v]) {
        out[0] = layout[v] == -3 ? (long)packed[v] :
                 layout[v] == -2 ? (long)bytes : handle;
        out[1] = available;
    }
    return layout[v];
}

long coil_native_index(long ctx, long handle, long i) {
    long v = vector(handle);
    if (ctx != CTX || v != reads % inputs || i != first + reads / inputs ||
        i < 0 || i >= length) __builtin_trap();
    ++reads;
    return data[v][i];
}

long coil_native_rc(long ctx, long result, long how) {
    if (ctx != CTX || how || panics || retains++) __builtin_trap();
    retained = result;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++ || retains) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

static void reset(long first_read) {
    first = first_read;
    views = reads = retains = panics = 0;
}

static int check(counter *fn, long matches, long disabled) {
    reset(start);
    long result = fn(CTX, LEFT, inputs == 1 ? key : RIGHT, start, -5);
    return result == matches - 5 && retained == result && retains == 1 && !panics &&
           views == inputs && reads == (disabled ? inputs * (length - start) : 0);
}

static int overflow(counter *fn, long lane, long location) {
    reset(lane);
    return !fn(CTX, LEFT, inputs == 1 ? key : RIGHT, start, 0x7fffffffffffffffL) &&
           panics == 1 && reason == 1 && site == location && !retains &&
           views == inputs && reads == inputs;
}

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

int main(void) {
    static counter *const ints[] = {count_int_eq, count_int_ne, count_int_lt,
                                    count_int_le, count_int_gt, count_int_ge};
    static counter *const floats[] = {count_float_eq, count_float_ne, count_float_lt,
                                      count_float_le, count_float_gt, count_float_ge};
    // Relative to -1, three lanes are smaller, one equal and six larger.
    static const long integer[] = {0, 0, -0x7fffffffffffffffL - 1, -7, -3, -1,
                                   0, 0, 1, 2, 7, 0x7fffffffffffffffL};
    static const long int_matches[] = {1, 9, 3, 4, 6, 7};
    static const long int_first[] = {5, 2, 2, 2, 6, 5};
    inputs = 1;
    for (long i = 0; i < length; ++i) data[0][i] = integer[i];
    for (long i = 0; i < 6; ++i) {
        layout[0] = 0;
        if (!check(ints[i], int_matches[i], 1)) return 1;
        layout[0] = 1;
        if (!check(ints[i], int_matches[i], 0)) return 2;
        if (!overflow(ints[i], int_first[i], 1 + 3 * i)) return 3;
    }

    // Keep the same relation to the key as above, including the first
    // true lane for every predicate. Both 128 and 255 must zero-extend.
    static const unsigned char values[] = {128, 128, 0, 64, 127, 128, 129, 130, 131, 132, 254, 255};
    key = 128;
    for (long i = 0; i < length; ++i) data[0][i] = bytes[i] = values[i];
    layout[0] = -2;
    for (long i = 0; i < 6; ++i) {
        if (!check(ints[i], int_matches[i], 0)) return 7;
        if (!overflow(ints[i], int_first[i], 1 + 3 * i)) return 8;
    }
    available = length - 1;
    if (!check(count_int_gt, 6, 1)) return 9;
    available = length;
    layout[0] = -99;
    if (!check(count_int_gt, 6, 1)) return 10;

    // Three unordered pairs contribute only to !=. Both signs of zero
    // compare equal, as do the two positive infinities.
    const float nan = __builtin_nanf(""), inf = __builtin_inff();
    float left[] = {0, 1, nan, 0, -0.0f, -2, -1, 1, 4, inf, 0, nan};
    float right[] = {0, 0, 1, -0.0f, 0, 1, 0, 2, 0, inf, nan, nan};
    static const long float_matches[] = {3, 7, 3, 6, 1, 4};
    static const long float_first[] = {3, 2, 5, 3, 8, 3};
    inputs = 2;
    for (long i = 0; i < length; ++i) {
        packed[0][i] = left[i];
        packed[1][i] = right[i];
        data[0][i] = bits(left[i]);
        data[1][i] = bits(right[i]);
    }
    // A byte view cannot supply a floating-point source.
    layout[0] = 1;
    layout[1] = -2;
    if (!check(count_float_eq, 3, 1)) return 11;
    for (long i = 0; i < 6; ++i) {
        layout[0] = 1;
        layout[1] = 0;
        if (!check(floats[i], float_matches[i], 1)) return 4;
        for (long mask = 0; mask < 4; ++mask) {
            layout[0] = mask & 1 ? -3 : 1;
            layout[1] = mask & 2 ? -3 : 1;
            if (!check(floats[i], float_matches[i], 0)) return 5;
            if (!overflow(floats[i], float_first[i], 20 + 4 * i)) return 6;
        }
    }
    return 0;
}
