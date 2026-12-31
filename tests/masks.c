// Mapped bitwise folds and predicates share an absolute start index.
// Scalar retries read each element once, even for the conditional sum.
extern long fold_and(long, long, long, long);
extern long fold_or(long, long, long, long);
extern long fold_xor(long, long, long, long);
extern long sum_above(long, long, long, long);
extern double scale_ints(long, long, long, double);
extern long masked_count(long, long, long, long);

enum { count = 13, start = 2 };
static unsigned char bytes[count];
static long data[count], context, layout, available;
static long views, reads, first, retains, retained, panics, reason, site;
#define CTX ((long)&context)
#define HANDLE ((long)data)
#define ARGS CTX, HANDLE

long coil_native_len(long handle) {
    if (handle != HANDLE) __builtin_trap();
    return count;
}

long coil_native_view(long handle, long store, long *out) {
    if (handle != HANDLE || store || !out || ++views > 1) __builtin_trap();
    if (layout) {
        out[0] = layout == -2 ? (long)bytes : handle;
        out[1] = available;
    }
    return layout;
}

long coil_native_index(long ctx, long handle, long index) {
    if (ctx != CTX || handle != HANDLE || index < 0 || index >= count ||
        index != first + reads++) __builtin_trap();
    return data[index];
}

long coil_native_rc(long ctx, long value, long how) {
    if (ctx != CTX || how || panics || retains++) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++ || retains) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

static void reset(long mode, long index) {
    layout = mode != 1;
    available = mode == 2 ? count - 1 : count;
    first = index;
    views = reads = panics = retains = 0;
}

static int success(long value, long expected, long indexed, long requested) {
    return value == expected && !panics && retains == 1 && retained == expected &&
           reads == indexed && views == requested;
}

static int failed(long value, long code, long location, long indexed) {
    return !value && !retains && panics == 1 && reason == code && site == location &&
           reads == indexed;
}

static int byte_views(void) {
    long sum = 0, parity = 7, matches = 0;
    double scaled = 0.0;
    for (long i = 0; i < count; ++i) {
        data[i] = bytes[i] = (unsigned char)(i * 43 + 83);
        if (i < start) continue;
        if (data[i] > 127) sum += data[i];
        parity ^= data[i] & 255;
        matches += (data[i] & 128) == 0;
        scaled += (data[i] + 1) * -0.5;
    }
    reset(0, start);
    layout = -2;
    if (!success(fold_xor(ARGS, start, 255), parity, 0, 1)) return 14;
    reset(0, start);
    layout = -2;
    if (!success(masked_count(ARGS, start, 128), matches, 0, 1)) return 15;
    reset(0, start);
    layout = -2;
    if (scale_ints(ARGS, start, -0.5) != scaled || retains || panics || views != 1 || reads)
        return 16;
    // The branch and addition both read the same unsigned byte.
    reset(0, start);
    layout = -2;
    if (!success(sum_above(ARGS, start, 127), sum, 0, 1)) return 17;
    reset(2, start);
    layout = -2;
    if (!success(sum_above(ARGS, start, 127), sum, count - start, 1)) return 18;
    reset(0, start);
    layout = -99;
    if (!success(sum_above(ARGS, start, 127), sum, count - start, 1)) return 19;
    return 0;
}

int main(void) {
    const long max = 0x7fffffffffffffffL, min = -max - 1;
    const long mask = min | 5;
    long common = -1, any = 0, parity = 7, matches = 0, total = 0;
    for (long i = 0; i < count; ++i) {
        data[i] = i < start ? -1 : 16 | (i & 7);
        if (i >= start) {
            common &= data[i] | mask;
            any |= data[i] ^ mask;
            parity ^= data[i] & mask;
            matches += (data[i] & mask) == 0;
        }
    }
    // Declined and short views must restart at start, preserving each seed.
    for (long mode = 0; mode < 3; ++mode) {
        long indexed = mode ? count - start : 0;
        reset(mode, start);
        if (!success(fold_and(ARGS, start, mask), common, indexed, 1)) return 1;
        reset(mode, start);
        if (!success(fold_or(ARGS, start, mask), any, indexed, 1)) return 2;
        reset(mode, start);
        if (!success(fold_xor(ARGS, start, mask), parity, indexed, 1)) return 3;
        reset(mode, start);
        if (!success(masked_count(ARGS, start, mask), matches, indexed, 1)) return 4;
    }
    // A floating accumulator says nothing about the range of integer
    // inputs. Check the increment before converting to double.
    double scaled = 0.0;
    for (long i = start; i < count; ++i) scaled += (double)(data[i] + 1) * -0.5;
    for (long mode = 0; mode < 3; ++mode) {
        reset(mode, start);
        if (scale_ints(ARGS, start, -0.5) != scaled || retains || panics ||
            views != 1 || reads != (mode ? count - start : 0)) return 12;
    }
    data[5] = max;
    reset(0, 5);
    if (scale_ints(ARGS, start, -0.5) != 0.0 || !failed(0, 1, 13, 1) || views != 1)
        return 13;

    reset(0, count);
    if (!success(fold_xor(ARGS, count, mask), 7, 0, 0)) return 5;
    reset(0, start);
    if (!failed(masked_count(ARGS, -1, mask), 5, 9, 0) || views) return 6;

    for (long i = 0; i < count; ++i) {
        data[i] = i < start ? max : i == start ? min : i - 8;
        if (i >= start && data[i] > -3) total += data[i];
    }
    for (long mode = 0; mode < 3; ++mode) {
        // Repeated reads at the same offset share one view.
        reset(mode, start);
        long value = sum_above(ARGS, start, -3);
        if (!success(value, total, mode ? count - start : 0, 1)) return 7;
    }
    reset(0, count);
    if (!success(sum_above(ARGS, count, 0), 0, 0, 0)) return 8;
    reset(0, start);
    if (!failed(sum_above(ARGS, -1, 0), 5, 6, 0) || views) return 9;

    // A selected MAX overflows after any positive prefix. Resume with
    // that prefix at the failing lane and report the scalar add site.
    for (long i = 0; i < count; ++i) data[i] = 1;
    for (long lane = start + 1; lane < count; ++lane) {
        data[lane] = max;
        reset(0, lane);
        if (!failed(sum_above(ARGS, start, 0), 1, 7, 1) || !views) return 10;
        reset(1, start);
        if (!failed(sum_above(ARGS, start, 0), 1, 7, lane - start + 1) || views != 1) return 11;
        data[lane] = 1;
    }
    return byte_views();
}
