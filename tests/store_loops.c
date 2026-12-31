// The checked scalar continuation reads a lane before committing its
// store. A later fault must leave all previously written words visible.
extern long scale(long, long, long, double, long);
extern long map_total(long, long, long, long);
extern double dot_keep(long, long, long, long, long);

enum { count = 9, start = 2 };
static long data[3][count], lengths[3], expected[count], output, inputs;
static long views, state[3], available[3], before[count], resume;
static long context, reads, writes, panics, reason, site, retains, retained;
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
    long v = views++;
    if (v > inputs || !out || reads || writes || store != (v == inputs) ||
        handle != (store ? OUT : v ? B : A)) __builtin_trap();
    if (state[v] == 1) {
        out[0] = handle;
        out[1] = available[v];
    }
    return state[v];
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || panics || i != resume + writes || i >= coil_native_len(handle) ||
        handle != (reads % inputs ? B : A) || reads >= (writes + 1) * inputs)
        __builtin_trap();
    // A speculative prefix must end before the first retried store.
    if (!reads && data[output][i] != before[i]) __builtin_trap();
    ++reads;
    return ((long *)handle)[i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || panics || handle != OUT || i != resume + writes || i >= lengths[output] ||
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

static void reset(long out, long sources) {
    output = out;
    inputs = sources;
    writes = reads = panics = retains = 0;
    resume = start;
    views = 0;
    for (long i = 0; i < 3; ++i) {
        lengths[i] = available[i] = count;
        state[i] = 1;
    }
    for (long i = 0; i < count; ++i) {
        data[0][i] = -9;
        before[i] = data[output][i];
    }
}

static int contents(long stored) {
    for (long i = 0; i < count; ++i) {
        long written = i >= start && i < start + stored;
        if (data[output][i] != (written ? expected[i] : before[i])) return 0;
    }
    return 1;
}

static int failed(long value, long code, long location, long stored, long loaded, long requested) {
    return !value && !retains && panics == 1 && reason == code && site == location &&
           views == requested &&
           writes == stored - (resume - start) && reads == loaded && contents(stored);
}

static int complete(long scalar, long requested) {
    return !panics && views == requested && reads == inputs * writes &&
           writes == (scalar ? count - start : 0) && contents(count - start);
}

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

static int map_boundaries(long edge, long step) {
    // At either endpoint x + x + 1 still fits. Reach MAX or MIN in the
    // reduction, then cancel to zero without overflowing any prefix.
    long other = -1 - edge;
    data[1][start] = data[1][start + 1] = edge;
    data[1][start + 2] = step > 0 ? 1 : 0;
    data[1][start + 3] = data[1][start + 4] = other;
    data[1][start + 5] = step > 0 ? 1 : 2;
    data[1][start + 6] = 0;
    for (long i = start; i < count; ++i) expected[i] = 2 * data[1][i] + 1;
    reset(0, 1);
    if (map_total(CTX, OUT, A, start) || !complete(0, 2) || retains != 1 || retained)
        return 1;

    // Crossing that accumulator limit by one commits the current store
    // on scalar replay, even though the next lane would cancel the sum.
    data[1][start + 3] = step;
    expected[start + 3] = 2 * step + 1;
    reset(0, 1);
    resume = start + 3;
    if (!failed(map_total(CTX, OUT, A, start), 1, 7, 4, 1, 2)) return 2;

    // One unit outside the mapping range fails before any store on that
    // lane. Even an empty committed prefix must have tried both views.
    for (long lane = start; lane < count; ++lane) {
        data[1][lane] = edge + step;
        reset(0, 1);
        resume = lane;
        if (!failed(map_total(CTX, OUT, A, start), 1, 5, lane - start, 1, 2)) return 3;
        data[1][lane] = 0;
        expected[lane] = 1;
    }
    return 0;
}

int main(void) {
    for (long i = 0; i < count; ++i) {
        data[1][i] = bits(i - 3.5);
        expected[i] = bits((i - 3.5) * -0.5 + 1.0);
    }
    reset(0, 1);
    lengths[0]--;
    if (scale(CTX, OUT, A, -0.5, start) != -1 || views || reads || writes || panics || retains)
        return 1;
    reset(0, 1);
    if (!failed(scale(CTX, OUT, A, -0.5, -1), 5, 0, 0, 0, 0)) return 2;
    reset(0, 1);
    state[1] = -3;
    if (scale(CTX, OUT, A, -0.5, start) != count || !complete(1, 2) ||
        retains != 1 || retained != count) return 11;
    reset(0, 1);
    if (scale(CTX, OUT, A, -0.5, start) != count || !complete(0, 2) ||
        retains != 1 || retained != count) return 17;
    reset(1, 1);
    if (scale(CTX, OUT, A, -0.5, start) != count || !complete(0, 2) ||
        retains != 1 || retained != count) return 3;

    long sum = 0;
    for (long i = 0; i < count; ++i) {
        data[1][i] = i - 4;
        expected[i] = 2 * data[1][i] + 1;
        if (i >= start) sum += data[1][i];
    }
    reset(0, 1);
    lengths[0] = start + 2;
    if (!failed(map_total(CTX, OUT, A, start), 5, 4, 2, 3, 0)) return 4;
    // Overflow in the expression precedes even a failing store bound.
    reset(0, 1);
    lengths[0] = start + 2;
    data[1][start + 2] = 0x7fffffffffffffffL;
    if (!failed(map_total(CTX, OUT, A, start), 1, 5, 2, 3, 0)) return 5;
    reset(0, 1);
    resume = start + 2;
    if (!failed(map_total(CTX, OUT, A, start), 1, 5, 2, 1, 2)) return 12;
    data[1][start + 2] = 0;
    reset(0, 1);
    state[0] = -2;
    if (map_total(CTX, OUT, A, start) != sum || !complete(1, 1) ||
        retains != 1 || retained != sum) return 13;
    reset(0, 1);
    if (map_total(CTX, OUT, A, start) != sum || !complete(0, 2) ||
        retains != 1 || retained != sum) return 18;
    reset(1, 1);
    if (map_total(CTX, OUT, A, start) != sum || !complete(0, 2) ||
        retains != 1 || retained != sum) return 6;

    // Each mapped value fits, but adding the third input overflows after
    // its output has already been committed.
    reset(0, 1);
    for (long i = 0; i < count; ++i) {
        data[1][i] = (1L << 62) - 1;
        expected[i] = 0x7fffffffffffffffL;
    }
    resume = start + 2;
    if (!failed(map_total(CTX, OUT, A, start), 1, 7, 3, 1, 2)) return 7;
    // In place, a prematurely committed output would corrupt the retry.
    reset(1, 1);
    resume = start + 2;
    if (!failed(map_total(CTX, OUT, A, start), 1, 7, 3, 1, 2)) return 14;

    if (map_boundaries((1L << 62) - 1, 1)) return 20;
    if (map_boundaries(-(1L << 62), -1)) return 21;

    // Ordered addition loses the first unit before cancellation.
    for (long i = 0; i < count; ++i) {
        double product = i == start ? 0x1p54 : i == start + 2 ? -0x1p54 :
                         i == start + 1 || i == start + 3 ? 1.0 : 0.0;
        data[1][i] = bits(product * 0.5);
        data[2][i] = bits(2.0);
        expected[i] = bits(product);
    }
    reset(0, 2);
    lengths[0] = lengths[2] = start + 3;
    if (!failed(bits(dot_keep(CTX, OUT, A, B, start)), 5, 10, 3, 7, 0)) return 8;
    reset(0, 2);
    lengths[0] = start + 3;
    if (!failed(bits(dot_keep(CTX, OUT, A, B, start)), 5, 11, 3, 8, 0)) return 9;
    for (long v = 0; v < 3; ++v) {
        reset(0, 2);
        state[v] = 0;
        if (dot_keep(CTX, OUT, A, B, start) != 1.0 || retains ||
            !complete(1, v + 1)) return 15;
        reset(0, 2);
        available[v] = count - 1;
        if (dot_keep(CTX, OUT, A, B, start) != 1.0 || retains ||
            !complete(1, 3)) return 16;
    }
    reset(0, 2);
    if (dot_keep(CTX, OUT, A, B, start) != 1.0 || retains || !complete(0, 3)) return 19;
    reset(2, 2);
    if (dot_keep(CTX, OUT, A, B, start) != 1.0 || retains || !complete(0, 3)) return 10;
    return 0;
}
