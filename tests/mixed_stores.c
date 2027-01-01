// Independently vary the physical layout of each input and the destination.
// The scalar callbacks must pick up at the first uncommitted lane.
extern double mixed_product(long, long, long, long, long);
extern long mixed_sum(long, long, long, long, long);
extern long mixed_keep(long, long, long, long);

enum { start = 2, retry = 5, count = 9 };
static long words[3][count], state[3], lengths[3], expected[count];
static unsigned char bytes[3][count];
static float singles[3][count];
static long context, inputs, views, reads, writes, resume, reason, site, retains, retained;
static int destination = 2;
#define CTX ((long)&context)
#define ARGS CTX, (long)words[destination], (long)words[0], (long)words[1], start

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

long coil_native_len(long handle) {
    for (int row = 0; row < 3; ++row)
        if (handle == (long)words[row]) return lengths[row];
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    long write = views == inputs;
    long row = write ? destination : views;
    if (views++ > inputs || !out || handle != (long)words[row] || store != write || reads)
        __builtin_trap();
    out[0] = state[row] == -2 ? (long)bytes[row] :
             state[row] == -3 ? (long)singles[row] : handle;
    out[1] = lengths[row];
    return state[row];
}

static long output(long i) {
    if (state[2] == -2) return bytes[2][i];
    if (state[2] == -3) return bits(singles[2][i]);
    return words[2][i];
}

long coil_native_index(long ctx, long handle, long i) {
    long row = reads % inputs;
    if (ctx != CTX || reason || handle != (long)words[row] || i != resume + writes ||
        reads / inputs != writes || i >= lengths[row]) __builtin_trap();
    if (!reads && output(i) != expected[0]) __builtin_trap();
    ++reads;
    return words[row][i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || reason || handle != (long)words[2] || i != resume + writes ||
        reads != inputs * (writes + 1) || i >= lengths[2] || value != expected[i])
        __builtin_trap();
    // Model widening on the first scalar store. Preserve the direct prefix.
    if (!writes && state[2] < 0) {
        for (int j = 0; j < count; ++j) words[2][j] = output(j);
        state[2] = 1;
    }
    ++writes;
    return words[2][i] = value;
}

long coil_native_rc(long ctx, long value, long action) {
    if (ctx != CTX || reason || action || retains++) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || reason || retains || !code) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

enum scenario { direct, widen, wrong_int, wrong_float, short_input, short_output,
                map_overflow, reduce_overflow };

static int check(int product, int mask, enum scenario mode) {
    inputs = 2;
    views = reads = writes = reason = retains = 0;
    resume = count;
    for (int row = 0; row < 3; ++row) lengths[row] = count;
    state[0] = mask & 1 ? -2 : 1;
    state[1] = mask & 2 ? -3 : 1;
    state[2] = mask & 4 ? (product ? -3 : -2) : 1;
    long requested = 3, end = count, code = 0, location = 0, extra_reads = 0;
    if (mode == widen) resume = retry;
    if (mode == wrong_int || mode == wrong_float) {
        resume = start;
        requested = mode == wrong_int ? 1 : 2;
        state[requested - 1] = mode == wrong_int ? -3 : -2;
    }
    if (mode == short_input || mode == short_output) {
        requested = 0;
        resume = start;
        end = lengths[mode == short_input ? 1 : 2] = retry;
        code = 5;
        extra_reads = mode == short_input ? 1 : 2;
        location = (product ? 0 : 4) + extra_reads;
    }
    if (mode == map_overflow || mode == reduce_overflow) {
        resume = retry;
        code = 1;
        location = mode == map_overflow ? 7 : 8;
        // A failed accumulator update follows a successful scalar store.
        end = retry + (mode == reduce_overflow);
        extra_reads = mode == map_overflow ? 2 : 0;
    }

    double total = 0.5;
    long sum = 7;
    for (int i = 0; i < count; ++i) {
        long a = 200 + i;
        double b = i - 2.75;
        if (i == retry) {
            if (mode == widen) b = product ? 1.0 + 0x1p-22 : 60.5;
            if (mode == map_overflow || mode == reduce_overflow) {
                a = 0x7fffffffffffffffL;
                b = mode == map_overflow ? 1.0 : 0.0;
            }
        }
        bytes[0][i] = (unsigned char)(words[0][i] = a);
        singles[1][i] = (float)b;
        words[1][i] = bits(b);
        bytes[2][i] = 42;
        singles[2][i] = 42.0f;
        words[2][i] = expected[i] = product ? bits(42.0) : 42;
        if (i < start || i >= end) continue;
        if (product) {
            expected[i] = bits(a * b);
            total += a * b;
        } else {
            expected[i] = a + (long)b;
            if (!code) sum += expected[i];
        }
    }
    long result = product ? bits(mixed_product(ARGS)) : mixed_sum(ARGS);
    if (result != (code ? 0 : product ? bits(total) : sum) ||
        views != requested || reason != code || (code && site != location) ||
        retains != (!product && !code) || (retains && retained != sum) ||
        writes != end - resume || reads != 2 * writes + extra_reads) return 0;
    for (int i = 0; i < count; ++i)
        if (output(i) != expected[i]) return 0;
    return 1;
}

// Store a converted value, but accumulate the integer before conversion.
// Large words lose low bits in F64, and packed F32 may force scalar replay.
static int keep(int mask, int loss) {
    inputs = 1;
    views = reads = writes = reason = retains = 0;
    resume = loss ? retry : count;
    lengths[0] = lengths[2] = count;
    state[0] = mask & 1 ? -2 : 1;
    state[2] = mask & 2 ? -3 : 1;
    long sum = 0;
    for (int i = 0; i < count; ++i) {
        long a = 255 - i;
        if (i == retry && !(mask & 1))
            a = loss ? (1L << 24) + 1 : -(1L << 54) + 1;
        words[0][i] = a;
        bytes[0][i] = (unsigned char)a;
        singles[2][i] = 42.0f;
        words[2][i] = bits(42.0);
        expected[i] = i < start ? bits(42.0) : bits((double)a);
        if (i >= start) sum += a;
    }
    long result = mixed_keep(CTX, (long)words[2], (long)words[0], start);
    if (result != sum || retains != 1 || retained != sum || reason || views != 2 ||
        reads != count - resume || writes != reads) return 0;
    for (int i = 0; i < count; ++i)
        if (output(i) != expected[i]) return 0;
    return 1;
}

// The destination may be the input of the matching type. Check both
// operand orders with packed storage and a nonzero starting index.
static int in_place(int product) {
    destination = product;
    inputs = 2;
    views = reads = writes = reason = retains = 0;
    resume = count;
    lengths[0] = lengths[1] = count;
    state[0] = -2;
    state[1] = -3;
    double total = 0.5;
    long sum = 7;
    for (int i = 0; i < count; ++i) {
        bytes[0][i] = i + 1;
        singles[1][i] = i + 0.5f;
        if (i >= start) {
            total += (i + 1) * (i + 0.5);
            sum += 2 * i + 1;
        }
    }
    long result = product ? bits(mixed_product(ARGS)) : mixed_sum(ARGS);
    if (result != (product ? bits(total) : sum) || views != 3 || reason ||
        reads || writes || retains != !product) return 0;
    for (int i = 0; i < count; ++i) {
        if (bytes[0][i] != (!product && i >= start ? 2 * i + 1 : i + 1)) return 0;
        if (singles[1][i] != (product && i >= start ? (i + 1) * (i + 0.5) : i + 0.5)) return 0;
    }
    return 1;
}

int main(void) {
    for (int product = 0; product <= 1; ++product) {
        for (int mask = 0; mask < 8; ++mask)
            if (!check(product, mask, direct)) return 1 + 8 * product + mask;
        for (int mode = widen; mode <= short_output; ++mode)
            if (!check(product, 7, mode)) return 20 + 10 * product + mode;
    }
    if (!check(0, 2, map_overflow)) return 41;
    if (!check(0, 2, reduce_overflow)) return 42;
    for (int mask = 0; mask < 4; ++mask)
        if (!keep(mask, 0)) return 43 + mask;
    if (!keep(2, 1)) return 47;
    if (!in_place(0)) return 48;
    if (!in_place(1)) return 49;
    return 0;
}
