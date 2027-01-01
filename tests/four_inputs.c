// A store and an independent sum use disjoint pairs of typed read views.
extern long four_total(long, long, long, long, long, long, long);

enum { start = 2, retry = 5, count = 9, output = 4 };
enum scenario { direct, short_view, widen, term_overflow, sum_overflow };
static long words[5][count], expected[count], states[5];
static unsigned char bytes[5][count];
static float singles[5][count];
static long context, mode, views, reads, writes, resume, retains, retained, panic;
#define CTX ((long)&context)
#define HANDLE(row) ((long)words[row])

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

long coil_native_len(long handle) {
    for (int row = 0; row <= output; ++row)
        if (handle == HANDLE(row)) return count;
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    long row = views++;
    if (row > output || handle != HANDLE(row) || store != (row == output) || reads || !out)
        __builtin_trap();
    out[0] = states[row] == -2 ? (long)bytes[row] :
             states[row] == -3 ? (long)singles[row] : handle;
    out[1] = mode == short_view && row == 3 ? retry : count;
    return states[row];
}

static long value_at(long i) {
    return states[output] == -3 ? bits(singles[output][i]) : words[output][i];
}

long coil_native_index(long ctx, long handle, long i) {
    long row = reads % 4;
    if (ctx != CTX || panic || handle != HANDLE(row) || i != resume + writes ||
        reads / 4 != writes || i >= count || value_at(i) != bits(42.0))
        __builtin_trap();
    ++reads;
    return words[row][i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || panic || handle != HANDLE(output) || i != resume + writes ||
        reads != 4 * (writes + 1) || i >= count || value != expected[i])
        __builtin_trap();
    if (!writes && states[output] == -3) {
        // The retry must see the old accumulator. Widen only once, after
        // checking that the first unrepresentable lane was left untouched.
        for (int j = 0; j < count; ++j) words[output][j] = value_at(j);
        states[output] = 1;
    }
    ++writes;
    return words[output][i] = value;
}

long coil_native_rc(long ctx, long value, long action) {
    if (ctx != CTX || panic || action || retains++) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long site) {
    if (ctx != CTX || code != 1 || panic || retains) __builtin_trap();
    panic = site;
    return 0;
}

static int check(int mask, enum scenario scenario) {
    views = reads = writes = retains = panic = 0;
    mode = scenario;
    for (int row = 0; row <= output; ++row)
        states[row] = mask & (1 << row) ? (row == 0 || row == 3 ? -2 : -3) : 1;
    resume = mode == direct ? count : mode == short_view ? start : retry;
    // Both checked additions follow the store in the scalar continuation.
    long site = mode == term_overflow ? 5 : mode == sum_overflow ? 6 : 0;
    long end = site ? retry + 1 : count;
    long total = 7;
    for (int i = 0; i < count; ++i) {
        long a = i + 21, d = 3 * i;
        double b = i * 0.5, c = i + 0.75;
        if (mode == widen && i == retry) b = 0x1p-24;
        if (site && i == retry) {
            d = 0x7fffffffffffffffL;
            c = mode == term_overflow ? 1.0 : 0.0;
        }
        bytes[0][i] = (unsigned char)(words[0][i] = a);
        singles[1][i] = (float)b;
        words[1][i] = bits(b);
        singles[2][i] = (float)c;
        words[2][i] = bits(c);
        bytes[3][i] = (unsigned char)(words[3][i] = d);
        singles[output][i] = 42.0f;
        words[output][i] = bits(42.0);
        expected[i] = bits(i < start || i >= end ? 42.0 : a - b);
        if (!site && i >= start) total += (long)c + d;
    }
    long result = four_total(CTX, HANDLE(output), HANDLE(0), HANDLE(1), HANDLE(2), HANDLE(3), start);
    if (result != (site ? 0 : total) || views != 5 || writes != end - resume ||
        reads != 4 * writes || panic != site || retains != !site || (retains && retained != total))
        return 0;
    for (int i = 0; i < count; ++i)
        if (value_at(i) != expected[i]) return 0;
    return 1;
}

int main(void) {
    for (int mask = 0; mask < 32; ++mask)
        if (!check(mask, direct)) return mask + 1;
    if (!check(15, short_view)) return 33;
    if (!check(7, term_overflow)) return 34;
    if (!check(7, sum_overflow)) return 35;
    if (!check(31, widen)) return 36;
    return 0;
}
