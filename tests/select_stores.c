// Each condition and its true value read the same input. The one-arm
// loop also reads the old destination before obtaining a write view.
extern long select_int(long, long, long, long, long, long);
extern long select_float(long, long, long, long, double, double);
extern long select_keep(long, long, long, long, long);

enum { count = 10, start = 1, retry = 5 };
enum operation { integer, floating, keep };
enum scenario { direct, decline, widen, short_true, short_false };
static long words[2][count], expected[count], layout[2];
static unsigned char bytes[2][count];
static float singles[2][count];
static long views, reads, writes, resume, retains, retained, reason, site, limit;
static int context;
static enum operation op;
static enum scenario mode;
#define CTX ((long)&context)
#define INPUT ((long)words[0])
#define OUT ((long)words[1])

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

static long output(long i) {
    if (layout[1] == -2) return bytes[1][i];
    if (layout[1] == -3) return bits(singles[1][i]);
    return words[1][i];
}

long coil_native_len(long handle) {
    if (handle == INPUT) return count;
    if (handle == OUT) return limit;
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    int row = views != 0;
    long last = op == keep ? 2 : 1;
    if (reads || !out || views > last || store != (views == last) ||
        handle != (row ? OUT : INPUT)) __builtin_trap();
    ++views;
    if (mode == decline && store) return 0;
    out[0] = layout[row] == -2 ? (long)bytes[row] :
             layout[row] == -3 ? (long)singles[row] : handle;
    out[1] = row ? limit : count;
    return layout[row];
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || reason || handle != INPUT || i != resume + reads ||
        i >= count || output(i) != expected[0]) __builtin_trap();
    ++reads;
    return words[0][i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || reason || handle != OUT || i != resume + reads - 1 ||
        i >= limit || value != expected[i]) __builtin_trap();
    if (layout[1] < 0) {
        for (long j = 0; j < count; ++j) words[1][j] = output(j);
        layout[1] = 1;
    }
    ++writes;
    return words[1][i] = value;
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

static int check(enum operation operation, int mask, enum scenario scenario) {
    op = operation;
    mode = scenario;
    views = reads = writes = retains = reason = 0;
    limit = mode == short_true || mode == short_false ? retry : count;
    resume = mode == direct ? count : mode == widen ? retry : start;
    long packed = op == floating ? -3 : -2;
    layout[0] = mask & 1 ? packed : 1;
    layout[1] = mask & 2 ? packed : 1;
    long stores = 0, stop = count, failure = -1;
    double fallback = mode == widen ? 1.0 + 0x1p-25 : -2.5;
    for (long i = 0; i < count; ++i) {
        // Equal, unordered and signed-zero inputs distinguish the two arms.
        long x = i % 3 + 1;
        double y = i == 1 ? -0.0 : i == 2 ? __builtin_nan("") : i - 3.0;
        if (mode == widen) {
            // An unrepresentable false value must not stop a true lane.
            x = i == retry ? 300 : 3;
            y = i == retry ? -1.0 : 1.0;
        }
        if (i >= limit) {
            x = mode == short_true ? 3 : 2;
            y = mode == short_true ? 0.0 : -1.0;
        }
        words[0][i] = op == floating ? bits(y) : x;
        bytes[0][i] = (unsigned char)x;
        singles[0][i] = (float)y;
        words[1][i] = expected[i] = op == floating ? bits(42.0) : 42;
        bytes[1][i] = 42;
        singles[1][i] = 42.0f;
        if (i < start || i >= stop) continue;
        int take = op == floating ? y >= 0.0 : x > 2;
        if (op == keep && !take) continue;
        if (i >= limit) {
            failure = 4 * op + (take ? 1 : 2);
            stop = i + 1;
            continue;
        }
        expected[i] = op == floating ? bits(take ? y : fallback) : take ? x : 7;
        if (i >= resume) ++stores;
    }
    long result = op == floating ? select_float(CTX, OUT, INPUT, start, 0.0, fallback) :
                  op == keep ? select_keep(CTX, OUT, INPUT, start, 2) :
                               select_int(CTX, OUT, INPUT, start, 2, 7);
    if (views != (limit < count ? 0 : op == keep ? 3 : 2) ||
        reads != stop - resume || writes != stores) return 0;
    if (failure >= 0) {
        if (result || reason != 5 || site != failure || retains) return 0;
    } else if (result != count || reason || retains != 1 || retained != count) return 0;
    for (int i = 0; i < count; ++i)
        if (output(i) != expected[i]) return 0;
    return 1;
}

int main(void) {
    for (int operation = integer; operation <= keep; ++operation) {
        for (int mask = 0; mask < 4; ++mask)
            if (!check(operation, mask, direct)) return 1 + operation * 10 + mask;
        if (!check(operation, 3, decline)) return 5 + operation * 10;
        if (!check(operation, 2, widen)) return 6 + operation * 10;
        if (!check(operation, 0, short_true)) return 7 + operation * 10;
        if (!check(operation, 0, short_false)) return 8 + operation * 10;
    }
    return 0;
}
