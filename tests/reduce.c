// Trace the exact resume position when a reduction stops before a fault.
#if defined(__linux__) && !defined(CROSS_ENTRY)
#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
#endif
extern double sum_single(long, long, double);
extern double product_single(long, long, long);
extern double sum_float(long, long, double);
extern double product_float(long, long, long);
extern long total(long, long), product(long, long);
extern long common_bits(long, long), any_bits(long, long);
extern long parity(long, long, long, long);
extern long total_range(long, long, long, long, long);
extern double single_range(long, long, long, long, double);
extern long parity_range(long, long, long, long, long);
static long data[32], length, checks, reads, trace[64];
static long views, state, available;
static long *storage = data;
static unsigned char octets[32], *bytes = octets;
static float packed[32], *singles = packed;
static long panics, reason, site, counted, word;
#define CTX ((long)&reads)
#define ARGS CTX, (long)data

long coil_native_len(long handle) {
    if (handle != (long)data) __builtin_trap();
    ++checks;
    return length;
}
long coil_native_view(long handle, long store, long *out) {
    if (handle != (long)data || store || !out || views++) __builtin_trap();
    if (state) {
        out[0] = state == 1 ? (long)storage :
                 state == -2 ? (long)bytes : state == -3 ? (long)singles : 0;
        out[1] = available;
    }
    return state;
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
    views = reads = panics = checks = counted = 0;
}
static int success(long got, long expected, long n) {
    if (panics || got != expected || counted != 1 || word != expected || reads != n) return 0;
    for (long i = 0; i < n; ++i)
        if (trace[i] != i) return 0;
    return checks == 1 + (n > 0);
}
static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}
static int float_success(double got, double expected, long n) {
    if (panics || counted || bits(got) != bits(expected) || reads != n) return 0;
    for (long i = 0; i < n; ++i)
        if (trace[i] != i) return 0;
    return checks == 1 + (n > 0);
}
static int floating(void) {
    // Volatile reference accumulators round to double at every step.
    volatile double sum = -0.0, product = 1.0;
    volatile float sum32 = -0.0f, product32 = 1.0f;
    for (length = 0; length <= 24; ++length) {
        reset();
        if (!float_success(sum_float(ARGS, -0.0), sum, length)) return 11;
        reset();
        if (!float_success(product_float(ARGS, length), product, length)) return 12;
        reset();
        if (!float_success(sum_single(ARGS, -0.0), sum32, length)) return 20;
        reset();
        if (!float_success(product_single(ARGS, length), product32, length)) return 21;
        double x = length % 3 == 0 ? 1.1 : length % 3 == 1 ? -0.75 : 0.1;
        data[length] = bits(x);
        sum += x;
        product *= x;
        sum32 += (float)x;
        product32 *= (float)x;
    }
    // A rounded seed and the first add both lose a unit at 2^24.
    length = 2;
    data[0] = bits(1.0);
    data[1] = bits(-0x1p24);
    reset();
    if (!float_success(sum_single(ARGS, 16777217.0), 0.0, 2)) return 22;
    // A generic vector can supply a full word requiring input rounding.
    length = 1;
    data[0] = bits(16777217.0);
    reset();
    if (!float_success(sum_single(ARGS, -0x1p24), 0.0, 1)) return 25;
    length = 2;
    data[0] = bits(0x1p-126);
    data[1] = bits(0.5);
    reset();
    if (!float_success(product_single(ARGS, 2), 0x1p-127, 2)) return 23;
    reset();
    if (bits(product_single(ARGS, 3)) || panics != 1 || reason != 5 || site != 18 ||
        reads != 2 || counted) return 24;
    length = 3;
    data[0] = bits(0x1p54);
    data[1] = bits(-0x1p54);
    data[2] = bits(1.0);
    reset();
    if (!float_success(sum_float(ARGS, 0.0), 1.0, 3)) return 13;
    data[0] = bits(-0.0);
    data[1] = bits(2.0);
    reset();
    if (!float_success(product_float(ARGS, 2), -0.0, 2)) return 14;
    reset();
    if (!float_success(product_float(ARGS, -1), 1.0, 0)) return 15;
    data[0] = bits(0x1p-1022);
    data[1] = bits(0.5);
    reset();
    if (!float_success(product_float(ARGS, 2), 0x1p-1023, 2)) return 16;
    data[0] = bits(0x1p1023);
    data[1] = bits(2.0);
    reset();
    if (!float_success(product_float(ARGS, 2), __builtin_inf(), 2)) return 17;
    data[2] = bits(0.0);
    reset();
    if (!__builtin_isnan(product_float(ARGS, 3)) || reads != 3 || panics || counted) return 18;
    reset();
    if (bits(product_float(ARGS, 4)) || panics != 1 || reason != 5 || site != 14 ||
        reads != 3 || counted) return 19;
    return 0;
}
#if defined(__linux__) && !defined(CROSS_ENTRY)
// Trap even a single speculative lane past the end of each layout.
static int boundary(void) {
    long page = sysconf(_SC_PAGESIZE);
    if (page < (long)sizeof data) return 34;
    char *area = mmap(NULL, 2 * page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (area == MAP_FAILED || mprotect(area + page, page, PROT_NONE)) return 35;
    state = 1;
    for (length = 4; length <= 32; ++length) {
        available = length;
        storage = (long *)(area + page - length * sizeof(long));
        long expected = 19;
        for (long i = 0; i < length; ++i) {
            storage[i] = data[i];
            expected ^= data[i];
        }
        reset();
        if (parity(ARGS, length, 19) != expected || panics || reads || views != 1) return 36;
    }
    state = -3;
    for (length = 4; length <= 32; ++length) {
        available = length;
        singles = (float *)(area + page - length * sizeof(float));
        for (long i = 0; i < length; ++i) singles[i] = 0.5f;
        reset();
        if (sum_single(ARGS, 0.0) != length * 0.5 || panics || reads || views != 1) return 49;
    }
    state = -2;
    for (length = 4; length <= 32; ++length) {
        available = length;
        bytes = (unsigned char *)(area + page - length);
        long expected = 0;
        for (long i = 0; i < length; ++i) {
            bytes[i] = 128 + i;
            expected ^= bytes[i];
        }
        reset();
        if (parity(ARGS, length, 0) != expected || panics || reads || views != 1) return 54;
    }
    bytes = octets;
    storage = data;
    singles = packed;
    state = 0;
    return munmap(area, 2 * page) ? 37 : 0;
}
#endif

static int ordered(void) {
    length = available = 12;
    state = 1;
    for (long i = 0; i < length; ++i) data[i] = 2;
    reset();
    if (total(ARGS) != 24 || panics || counted != 1 || reads || views != 1) return 38;
    reset();
    if (product(ARGS) != 4096 || panics || counted != 1 || reads || views != 1) return 39;
    // The continuation retries the first uncommitted lane exactly once.
    for (long i = 1; i < length; ++i) {
        data[i] = 0x7fffffffffffffffL;
        reset();
        if (total(ARGS) || reason != 1 || site != 1 || panics != 1 || counted ||
            reads != 1 || trace[0] != i || views != 1) return 40;
        reset();
        if (product(ARGS) || reason != 1 || site != 6 || panics != 1 || counted ||
            reads != 1 || trace[0] != i || views != 1) return 41;
        data[i] = 2;
    }
    reset();
    if (total_range(ARGS, 3, 10, -5) != 9 || panics || reads || views != 1) return 50;
    // A nonzero seed can overflow in the very first element of the slice.
    reset();
    if (total_range(ARGS, 3, 10, 0x7fffffffffffffffL) || reason != 1 || site != 23 ||
        panics != 1 || counted || reads != 1 || trace[0] != 3 || views != 1) return 51;
    available = length - 1;
    reset();
    if (!success(total(ARGS), 24, length) || views != 1) return 42;

    volatile double sum = -0.0, prod = 1.0;
    volatile float single_sum = -0.0f, single_prod = 1.0f;
    for (long i = 0; i < 32; ++i) {
        double x = i % 3 == 0 ? 1.1 : i % 3 == 1 ? -0.75 : 0.1;
        data[i] = bits(x);
        packed[i] = (float)x;
        sum += x;
        prod *= x;
        single_sum += packed[i];
        single_prod *= packed[i];
        length = available = i + 1;
        if (length < 4) continue;
        state = 1;
        reset();
        if (bits(sum_float(ARGS, -0.0)) != bits(sum) || views != 1 || reads || panics || counted) return 43;
        reset();
        if (bits(product_float(ARGS, length)) != bits(prod) || views != 1 || reads || panics || counted) return 44;
        for (long layout = 1; layout >= -3; layout -= 4) {
            state = layout;
            reset();
            if (bits(sum_single(ARGS, -0.0)) != bits(single_sum) || views != 1 || reads || panics || counted) return 45;
            reset();
            if (bits(product_single(ARGS, length)) != bits(single_prod) || views != 1 || reads || panics || counted) return 46;
        }
    }
    for (long start = 1; start < 9; ++start) {
        volatile float expected = -0.5f;
        for (long end = start; end < length; ++end) {
            expected += packed[end];
            if (end - start < 3) continue;
            for (long layout = 1; layout >= -3; layout -= 4) {
                state = layout;
                reset();
                if (bits(single_range(ARGS, start, end + 1, -0.5)) != bits(expected) ||
                    panics || reads || views != 1 || counted) return 52;
            }
        }
    }
    available = 30;
    reset();
    if (!float_success(sum_single(ARGS, -0.0), single_sum, length) || views != 1) return 53;
    length = available = 4;
    state = 1;
    data[0] = bits(0x1p54);
    data[1] = bits(1.0);
    data[2] = bits(-0x1p54);
    data[3] = bits(1.0);
    reset();
    if (sum_float(ARGS, 0.0) != 1.0 || reads || views != 1 || panics) return 47;
    state = -3;
    packed[0] = 0x1p24f;
    packed[1] = 1.0f;
    packed[2] = -0x1p24f;
    packed[3] = 1.0f;
    reset();
    if (sum_single(ARGS, 0.0) != 1.0 || reads || views != 1 || panics) return 48;
    state = 0;
    return 0;
}

static int bitwise(void) {
    long seed = -1234567, x = seed, bits = 0, common = -1;
    unsigned long random = 239;
    state = 1;
    for (length = 0; length < 32; ++length) {
        available = length;
        long fast = length >= 4, n = fast ? 0 : length;
        reset();
        long result = common_bits(ARGS);
        if (result != common || panics || counted != 1 || word != common || reads != n || views != fast) return 26;
        reset();
        result = any_bits(ARGS);
        if (result != bits || panics || counted != 1 || word != bits || reads != n || views != fast) return 28;
        reset();
        result = parity(ARGS, length, seed);
        if (result != x || panics || counted != 1 || word != x || reads != n || views != fast) return 29;
        random = random * 6364136223846793005UL + 1;
        data[length] = (long)random;
        bits |= data[length];
        common &= data[length];
        x ^= data[length];
    }
    available = length;
    for (long start = 1; start <= 8; ++start) {
        long expected = seed;
        for (long end = start; end <= length; ++end) {
            reset();
            long result = parity_range(ARGS, start, end, seed);
            long count = end - start, fast = count >= 4;
            if (result != expected || panics || counted != 1 || word != expected ||
                reads != (fast ? 0 : count) || views != fast) return 32;
            if (end < length) expected ^= data[end];
        }
    }
    reset();
    if (parity_range(ARGS, -1, 6, seed) || !panics || reason != 5 || reads || views) return 33;
    reset();
    if (parity(ARGS, 33, seed) || !panics || reason != 5 || site != 3 || reads != 32 || views) return 30;
    // A short view must not commit a prefix, regardless of layout.
    available = 31;
    for (state = 1; state >= -3; --state) {
        reset();
        if (!success(parity(ARGS, 32, seed), x, 32) || views != 1) return 31;
    }
    state = 0;
    return 0;
}

static int byte_views(void) {
    const long max = 0x7fffffffffffffffL;
    long seed = -1234567, x = seed, mask = -1, any = 0, sum = 0;
    state = -2;
    length = available = 13;
    for (long i = 0; i < length; ++i) {
        data[i] = bytes[i] = 128 + (i * 17 % 128);
        mask &= data[i];
        any |= data[i];
        if (i >= 3) {
            x ^= data[i];
            sum += data[i];
        }
    }
    reset();
    if (common_bits(ARGS) != mask || panics || reads || views != 1 || counted != 1) return 55;
    reset();
    if (any_bits(ARGS) != any || panics || reads || views != 1 || counted != 1) return 56;
    reset();
    if (parity_range(ARGS, 3, length, seed) != x || panics || reads || views != 1 ||
        counted != 1 || word != x) return 57;
    reset();
    if (total_range(ARGS, 3, length, -9) != sum - 9 || panics || reads || views != 1 ||
        counted != 1 || word != sum - 9) return 58;
    available--;
    reset();
    if (total_range(ARGS, 3, length, -9) != sum - 9 || panics || reads != length - 3 ||
        trace[0] != 3 || views != 1 || counted != 1) return 59;
    available++;
    // The accumulator reaches MAX just before each selected lane.
    long init = max;
    for (long i = 3; i < length; ++i) {
        reset();
        if (total_range(ARGS, 3, length, init) || panics != 1 || reason != 1 || site != 23 ||
            reads != 1 || trace[0] != i || views != 1 || counted) return 60;
        init -= data[i];
    }
    for (long i = 0; i < length; ++i) data[i] = bytes[i] = 255;
    reset();
    length = 7;
    if (product(ARGS) != 70110209207109375L || panics || reads || views != 1 ||
        counted != 1) return 61;
    reset();
    length = 13;
    if (product(ARGS) || panics != 1 || reason != 1 || site != 6 ||
        reads != 1 || trace[0] != 7 || views != 1 || counted) return 62;
    state = 0;
    return 0;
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
    int status = bitwise();
    if (!status) status = ordered();
    if (!status) status = byte_views();
#if defined(__linux__) && !defined(CROSS_ENTRY)
    if (!status) status = boundary();
#endif
    return status ? status : floating();
}
#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
