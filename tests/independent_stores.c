// The store expression defines the first two view slots. A reduction
// may consume the second slot alone or reverse them or add another.
extern long biased_total(long, long, long, long, long, long, long);
extern double reverse_delta(long, long, long, long, long);
extern long kept_bits(long, long, long, long, long);
extern long triple_total(long, long, long, long, long, long);

enum { count = 11, start = 2 };
static long data[4][count], expected[count], context, inputs, dest;
static unsigned char bytes[4][count];
static long packed, decline;
static long views, reads, writes, first, retains, retained, panics, site;
#define CTX ((long)&context)
#define OUT ((long)data[dest])
#define A ((long)data[1])
#define B ((long)data[2])
#define C ((long)data[3])

long coil_native_len(long handle) {
    if (handle != OUT && handle != A && handle != B && handle != C) __builtin_trap();
    return count;
}

long coil_native_view(long handle, long store, long *out) {
    if (!out || views > inputs || store != (views == inputs)) __builtin_trap();
    long row = store ? dest : views + 1;
    if (handle != (long)data[row]) __builtin_trap();
    if (views++ == decline) return 0;
    long narrow = packed & (1L << row);
    out[0] = narrow ? (long)bytes[row] : handle;
    out[1] = count;
    return narrow ? -2 : 1;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || handle != (long)data[1 + reads % inputs] ||
        i != first + writes || i >= count || reads >= inputs * (writes + 1))
        __builtin_trap();
    ++reads;
    return ((long *)handle)[i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || handle != OUT || i != first + writes || i >= count ||
        reads != inputs * (writes + 1) || value != expected[i]) __builtin_trap();
    ++writes;
    data[dest][i] = value;
    return value;
}

long coil_native_rc(long ctx, long result, long how) {
    if (ctx != CTX || how || panics || retains++) __builtin_trap();
    retained = result;
    return 0;
}

long report_panic(long ctx, long reason, long location) {
    if (ctx != CTX || reason != 1 || panics++ || retains) __builtin_trap();
    site = location;
    return 0;
}

static void reset(long out, long sources) {
    dest = out;
    inputs = sources;
    first = start;
    packed = 0;
    decline = -1;
    reads = writes = views = panics = retains = 0;
    for (long i = 0; i < count; ++i) {
        data[0][i] = -99;
        data[1][i] = 3 * i - 4;
        data[2][i] = i + 37;
        data[3][i] = i - 8;
        expected[i] = data[dest][i];
    }
}

static int complete(long got, long total, long scalar, long integer) {
    if (got != total || retains != integer || (integer && retained != total) ||
        panics || views != (scalar ? decline + 1 : inputs + 1) || writes != (scalar ? count - start : 0) ||
        reads != inputs * writes) return 0;
    for (long i = 0; i < count; ++i)
        if ((packed & (1L << dest) ? bytes[dest][i] : data[dest][i]) != expected[i]) return 0;
    return 1;
}

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

int main(void) {
    for (long out = 0; out <= 2; ++out) {
        reset(out, 2);
        long total = 0;
        for (long i = start; i < count; ++i) {
            expected[i] = data[1][i] + 11;
            total += data[2][i] * -7;
        }
        if (!complete(biased_total(CTX, OUT, A, B, start, 11, -7), total, 0, 1)) return 1;

        reset(out, 2);
        double sum = 0;
        for (long i = start; i < count; ++i) {
            double x = i * 0.5, y = 12.25 - i;
            data[1][i] = bits(x);
            data[2][i] = bits(y);
            expected[i] = bits(x - y);
            sum += y - x;
        }
        if (!complete(bits(reverse_delta(CTX, OUT, A, B, start)), bits(sum), 0, 0)) return 2;

        reset(out, 2);
        long parity = 7;
        for (long i = start; i < count; ++i) {
            expected[i] = data[1][i] - data[2][i];
            parity ^= data[2][i];
        }
        if (!complete(kept_bits(CTX, OUT, A, B, start), parity, 0, 1)) return 3;
    }

    // Overflow in the second expression follows the store. Its scalar
    // retry must still use the original right input even if it aliases out.
    reset(2, 2);
    first = start + 3;
    data[2][first] = 0x7fffffffffffffffL;
    for (long i = start; i <= first; ++i) expected[i] = data[1][i] + 11;
    if (biased_total(CTX, OUT, A, B, start, 11, -7) || views != 3 || reads != 2 ||
        writes != 1 || panics != 1 || site != 22 || retains) return 4;
    for (long i = 0; i < count; ++i)
        if (data[dest][i] != expected[i]) return 5;

    // The third source doubles as the destination. Exercise independent
    // input strides and a refusal just before the write view is requested.
    for (int mode = 0; mode < 3; ++mode) {
        reset(3, 3);
        if (mode == 1) packed = (1L << 1) | (1L << 3);
        if (mode == 2) decline = 2;
        long total = 0;
        for (long i = 0; i < count; ++i) {
            bytes[1][i] = data[1][i] = 120 + i;
            bytes[3][i] = data[3][i] = 3 * i;
            expected[i] = i < start ? data[3][i] : data[1][i] - data[2][i];
            if (i >= start) total += data[2][i] + data[3][i];
        }
        if (!complete(triple_total(CTX, OUT, A, B, C, start), total, mode == 2, 1))
            return 6 + mode;
    }

    // The scalar retry must see the old c[i] before storing x - y and
    // reporting overflow in y + z. Later elements must remain untouched.
    reset(3, 3);
    first = start + 3;
    data[3][first] = 0x7fffffffffffffffL;
    for (long i = start; i <= first; ++i) expected[i] = data[1][i] - data[2][i];
    if (triple_total(CTX, OUT, A, B, C, start) || views != 4 || reads != 3 ||
        writes != 1 || panics != 1 || site != 39 || retains) return 9;
    for (long i = 0; i < count; ++i)
        if (data[dest][i] != expected[i]) return 10;
    return 0;
}
