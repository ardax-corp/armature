// Trace the exact resume position when a reduction stops before a fault.
extern long total(long, long), product(long, long);
extern long common_bits(long, long), any_bits(long, long);
extern long parity(long, long, long, long);
static long data[32], length, checks, reads, trace[64];
static long panics, reason, site, counted, word;
#define CTX ((long)&reads)
#define ARGS CTX, (long)data

long coil_native_len(long handle) {
    if (handle != (long)data) __builtin_trap();
    ++checks;
    return length;
}
long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || handle != (long)data || i < 0 || i >= length || reads >= 64)
        __builtin_trap();
    trace[reads++] = i;
    return data[i];
}
long coil_native_rc(long ctx, long result, long how) {
    if (ctx != CTX || how || panics || counted++) __builtin_trap();
    word = result;
    return 0;
}
long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++ || counted) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}
static void reset(void) {
    reads = panics = checks = counted = 0;
}
static int success(long got, long expected, long n) {
    if (panics || got != expected || counted != 1 || word != expected || reads != n) return 0;
    for (long i = 0; i < n; ++i)
        if (trace[i] != i) return 0;
    return checks == 1 + (n > 0);
}
int main(void) {
    long sum = 0, mul = 1, bits = 0, common = -1, x = 17;
    for (length = 0; length <= 24; ++length) {
        reset();
        if (!success(total(ARGS), sum, length)) return 1;
        reset();
        if (!success(product(ARGS), mul, length)) return 2;
        reset();
        if (!success(common_bits(ARGS), common, length)) return 3;
        reset();
        if (!success(any_bits(ARGS), bits, length)) return 4;
        reset();
        if (!success(parity(ARGS, length, 17), x, length)) return 5;
        long v = data[length] = length % 3 + 1;
        sum += v;
        mul *= v;
        common &= v;
        bits |= v;
        x ^= v;
    }
    reset();
    if (!success(parity(ARGS, -1, 41), 41, 0)) return 6;
    reset();
    if (!success(parity(ARGS, 2, 7), 4, 2)) return 7;
    length = 3;
    reset();
    if (parity(ARGS, 4, 7) || !panics || reason != 5 || site != 3 || reads != 3) return 8;
    // Overflow precedes a cancelling term. Retry only the failing lane
    // in the scalar loop, never the already committed prefix.
    data[0] = 0x7fffffffffffffffL;
    data[1] = 1;
    data[2] = -1;
    reset();
    if (total(ARGS) || !panics || reason != 1 || site != 1 || reads != 3 ||
        trace[0] || trace[1] != 1 || trace[2] != 1) return 9;
    data[0] = -0x7fffffffffffffffL - 1;
    data[1] = -1;
    reset();
    if (product(ARGS) || !panics || reason != 1 || site != 6 || reads != 3 ||
        trace[0] || trace[1] != 1 || trace[2] != 1) return 10;
    return 0;
}
#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
