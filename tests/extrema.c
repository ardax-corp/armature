// Exercise ordered selections, including which operand supplies a tied zero.
#define DECLARE(name) \
    extern long name##_int(long, long, long); \
    extern double name##_float(long, long, double); \
    extern double name##_single(long, long, double)
DECLARE(min_first);
DECLARE(min_last);
DECLARE(max_first);
DECLARE(max_last);

static long words[32], length, state, reads, views, retained, result;
static float singles[32];
static unsigned char bytes[32];
#define HANDLE ((long)words)
#define CTX ((long)&reads)
#define ARGS CTX, HANDLE

long coil_native_len(long handle) {
    if (handle != HANDLE) __builtin_trap();
    return length;
}
long coil_native_view(long handle, long store, long *out) {
    if (handle != HANDLE || store || views++) __builtin_trap();
    if (state) {
        out[0] = state == 1 ? HANDLE : state == -2 ? (long)bytes : (long)singles;
        out[1] = length;
    }
    return state;
}
long coil_native_index(long ctx, long handle, long index) {
    if (ctx != CTX || handle != HANDLE || index != reads++ || index >= length) __builtin_trap();
    return words[index];
}
long coil_native_rc(long ctx, long word, long how) {
    if (ctx != CTX || how || retained++) __builtin_trap();
    result = word;
    return 0;
}
long report_panic(long ctx, long code, long site) {
    (void)ctx; (void)code; (void)site;
    __builtin_trap();
}

static long bits(double x) {
    union { double x; long w; } v = {.x = x};
    return v.w;
}

static int events(int integer) {
    long view = length >= 4;
    int ok = views == view && reads == (view && state ? 0 : length) && retained == integer;
    reads = views = retained = 0;
    return ok;
}

#define CHECK_INT(name, want) do { \
    if (name##_int(ARGS, seed) != (want) || result != (want) || !events(1)) return __LINE__; \
} while (0)
#define CHECK_FP(name, want) do { \
    double got = single ? name##_single(ARGS, seed) : name##_float(ARGS, seed); \
    if ((!__builtin_isnan(want) || !single) ? bits(got) != bits(want) : !__builtin_isnan(got)) return __LINE__; \
    if (!events(0)) return __LINE__; \
} while (0)

static int integers(void) {
    long seed = 7, lo = seed, hi = seed;
    unsigned long x = 1729;
    for (length = 0; length < 32; ++length) {
        CHECK_INT(min_first, lo);
        CHECK_INT(min_last, lo);
        CHECK_INT(max_first, hi);
        CHECK_INT(max_last, hi);
        x = x * 6364136223846793005ul + 1;
        long value = length == 28 ? -__LONG_MAX__ - 1 : length == 29 ? __LONG_MAX__ : (long)x;
        if (state == -2) {
            bytes[length] = (unsigned char)value;
            value = bytes[length];
        }
        words[length] = value;
        if (value < lo) lo = value;
        if (value > hi) hi = value;
    }
    return 0;
}

static int floating(double seed, int single) {
    double low = single ? (double)(float)seed : seed;
    double high = low, last_low = low, last_high = low;
    const double input[] = {-0.0, 0.0, __builtin_nan(""), -0.0, 0.0, -0.0, 16777217.0,
                            -16777217.0, __builtin_inf(), -__builtin_inf(), __builtin_nan("")};
    for (length = 0; ; ++length) {
        CHECK_FP(min_first, low);
        CHECK_FP(min_last, last_low);
        CHECK_FP(max_first, high);
        CHECK_FP(max_last, last_high);
        if (length == (long)(sizeof input / sizeof *input)) break;
        double x = input[length];
        words[length] = bits(x);
        singles[length] = (float)x;
        if (single) x = singles[length];
        if (x < low) low = x;
        if (x <= last_low) last_low = x;
        if (x > high) high = x;
        if (x >= last_high) last_high = x;
    }
    return 0;
}

int main(void) {
    for (int layout = 0; layout < 3; ++layout) {
        state = layout == 2 ? -2 : layout;
        int failure = integers();
        if (failure) return failure;
    }
    for (int layout = 0; layout < 3; ++layout) {
        state = layout == 2 ? -3 : layout;
        for (int single = state == -3; single <= 1; ++single) {
            double seeds[] = {0.0, -0.0, 16777217.0, __builtin_nan("0x123")};
            for (int i = 0; i < 4; ++i) {
                int failure = floating(seeds[i], single);
                if (failure) return failure;
            }
        }
    }
    return 0;
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
