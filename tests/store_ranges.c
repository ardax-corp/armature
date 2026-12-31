// Inputs are borrowed in expression order, then the destination is
// borrowed for writing. Scalar hooks must resume at the uncommitted lane.
extern long shifted_map(long, long, long, long, long);
extern long delta_total(long, long, long, long, long);
extern long delta_map(long, long, long, long, long);

enum { count = 11, start = 2, shift = 2, bias = 7 };
static long data[3][count + shift], lengths[3], expected[count];
static long context, output, inputs, first, views, decline, state;
static long reads, writes, panics, site, reason, retains, retained;
#define CTX ((long)&context)
#define OUT ((long)data[output])
#define A ((long)data[1])
#define B ((long)data[2])

long coil_native_len(long handle) {
    for (long i = 0; i < 3; ++i)
        if (handle == (long)data[i]) return lengths[i];
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    if (!out || views > inputs || store != (views == inputs) ||
        handle != (store ? OUT : views ? B : A)) __builtin_trap();
    long result = views++ == decline ? state : 1;
    if (result) {
        out[0] = handle;
        out[1] = coil_native_len(handle) - (result == 2);
    }
    return result == 2 ? 1 : result;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || panics || i != first + writes + (inputs == 1 ? shift : 0) ||
        i >= coil_native_len(handle) || handle != (reads % inputs ? B : A) ||
        reads >= (writes + 1) * inputs) __builtin_trap();
    ++reads;
    return ((long *)handle)[i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || panics || handle != OUT || i != first + writes || i >= lengths[output] ||
        reads != (writes + 1) * inputs || expected[i] != value) __builtin_trap();
    ++writes;
    data[output][i] = value;
    return value;
}

long coil_native_rc(long ctx, long value, long action) {
    if (ctx != CTX || action || panics || retains++) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++ || retains) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

static void reset(long sources, long dest) {
    output = dest;
    inputs = sources;
    first = start;
    decline = -1;
    writes = reads = views = panics = retains = 0;
    lengths[0] = lengths[2] = count;
    lengths[1] = count + (sources == 1 ? shift : 0);
    for (long i = 0; i < count + shift; ++i) {
        data[0][i] = -99;
        data[1][i] = 3 * i - 4;
        data[2][i] = 2 * i + 5;
    }
    for (long i = 0; i < count; ++i)
        expected[i] = i < start ? data[dest][i] :
                      sources == 1 ? data[1][i + shift] + bias : data[1][i] - data[2][i];
}

static long run(void) {
    return inputs == 1 ? shifted_map(CTX, OUT, A, start, bias) :
                         delta_map(CTX, OUT, A, B, start);
}

static int success(long value, long indexed) {
    if (value != count || panics || retains != 1 || retained != count ||
        writes != indexed || reads != indexed * inputs) return 0;
    for (long i = 0; i < count; ++i)
        if (data[output][i] != expected[i]) return 0;
    return 1;
}

static int failed(long value, long code, long location, long lane, long loaded) {
    if (value || retains || panics != 1 || reason != code || site != location ||
        writes != lane - first || reads != loaded) return 0;
    for (long i = 0; i < count; ++i)
        if (data[0][i] != (i < lane ? expected[i] : -99)) return 0;
    return 1;
}

int main(void) {
    const long max = 0x7fffffffffffffffL;
    for (long n = 1; n <= 2; ++n) {
        reset(n, 0);
        if (!success(run(), 0) || views != n + 1) return 1;
        // A short shifted view still covers count words. The last read
        // needs count + shift, so no partial writes may precede fallback.
        for (long side = 0; side <= n; ++side) {
            for (long mode = 0; mode <= 2; ++mode) {
                reset(n, 0);
                decline = side;
                state = mode == 1 ? -3 : mode;
                if (!success(run(), count - start) ||
                    views != (state == 2 ? n + 1 : side + 1)) return 2;
            }
        }
        // Overflow stops the fast path before the store. Only this lane
        // needs replay through the checked scalar continuation.
        for (long lane = start; lane < count; ++lane) {
            reset(n, 0);
            first = lane;
            if (n == 1) data[1][lane + shift] = max;
            else data[1][lane] = -max - 1;
            if (!failed(run(), 1, n == 1 ? 4 : 9, lane, n) || views != n + 1) return 3;
        }
    }
    for (long dest = 1; dest <= 2; ++dest) {
        reset(2, dest);
        if (!success(run(), 0) || views != 3) return 4;
    }
    // A sum of x+y cannot reuse the stored difference x-y. Leave both
    // effects to the original loop, with no attempt to borrow a view.
    reset(2, 0);
    long total = 0;
    for (long i = start; i < count; ++i) total += data[1][i] + data[2][i];
    if (delta_total(CTX, OUT, A, B, start) != total || views || panics ||
        reads != 2 * (count - start) || writes != count - start ||
        retained != total || retains != 1) return 8;
    // Logical bounds fail before borrowing any views. The scalar tail
    // writes every preceding result and checks inputs before the output.
    reset(1, 0);
    lengths[1]--;
    if (!failed(run(), 5, 0, count - 1, count - 1 - start) || views) return 5;
    reset(2, 0);
    lengths[0]--;
    if (!failed(run(), 5, 8, count - 1, 2 * (count - start)) || views) return 6;
    reset(2, 0);
    lengths[2]--;
    if (!failed(run(), 5, 7, count - 1, 2 * (count - start) - 1) || views) return 7;
    return 0;
}
