// Handles 1 and 2 denote boolean vectors. Handles 3 and 4 are the
// candidate results. Each argument position transfers one owner.
extern long assign(long, long, long, long, long, long) __asm__("assign$own");
extern long pick(long, long, long, long, long, long) __asm__("pick$own");
extern long ratio(long, long, long, long, long, long) __asm__("ratio$own");
extern long powered(long, long, long, long, long, long) __asm__("powered$own");
static long writes, stored_at;
static long expected_slots = 4, expected_reason = 5;
static long refs[5], site, queued, snapshot[4], left_length, first;
#define CTX ((long)refs)

long coil_native_len(long handle) {
    if (handle < 1 || handle > 2 || refs[handle] != 1) __builtin_trap();
    return handle == 1 ? left_length : 2;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || i < 0 || i >= coil_native_len(handle)) __builtin_trap();
    return handle == 1 ? first : (i == stored_at ? 1 : i);
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || handle != 2 || i < 0 || i >= coil_native_len(handle) ||
        value != 1 || refs[1] || writes++) __builtin_trap();
    stored_at = i;
    return value;
}

long coil_native_rc(long ctx, long handle, long how) {
    if (ctx != CTX || how != 1 || handle < 1 || handle > 4 || !refs[handle]) __builtin_trap();
    --refs[handle];
    return 0;
}

long report_panic(long ctx, long reason, long id) {
    if (ctx != CTX || reason != expected_reason || site != -1) __builtin_trap();
    site = id;
    return 0;
}

long queue_cleanup(long ctx, const long *words, long n) {
    if (ctx != CTX || n != expected_slots || site < 0 || queued++) __builtin_trap();
    for (long i = 0; i < n; ++i) snapshot[i] = words[i];
    return 0;
}

static int access_case(int writing, long len, long condition, long i, long b, long expected, long failure) {
    writes = 0;
    stored_at = -1;
    first = condition;
    left_length = len;
    queued = 0;
    site = -1;
    refs[1] = refs[2] = refs[3] = 1;
    ++refs[b];
    long result = (writing ? assign : pick)(CTX, 1, 2, i, 3, b);
    if (writes != (writing && condition && failure < 0)) return 3;
    if (result != expected || site != failure || queued != (failure >= 0)) return 1;
    if (queued) {
        if (snapshot[0] != (site == 0 ? 1 : 0) || snapshot[1] != 2 ||
            snapshot[2] != 3 || snapshot[3] != b) return 2;
        for (long j = 0; j < 4; ++j)
            if (snapshot[j]) coil_native_rc(CTX, snapshot[j], 1);
    } else {
        coil_native_rc(CTX, result, 1);
    }
    return refs[1] || refs[2] || refs[3] || refs[4];
}

static int check(long len, long condition, long i, long b, long expected, long failure) {
    return access_case(0, len, condition, i, b, expected, failure);
}

typedef long (*selector)(long, long, long, long, long, long);
static int arithmetic(selector fn, long condition, long x, long y, long expected, long failure, long reason) {
    first = condition;
    left_length = 1;
    expected_slots = 3;
    expected_reason = reason;
    site = -1;
    queued = 0;
    refs[1] = refs[3] = refs[4] = 1;
    long result = fn(CTX, 1, x, y, 3, 4);
    if (result != expected || site != failure || queued != (failure >= 0)) return 1;
    if (queued) {
        if (snapshot[0] || snapshot[1] != 3 || snapshot[2] != 4) return 2;
        coil_native_rc(CTX, snapshot[1], 1);
        coil_native_rc(CTX, snapshot[2], 1);
    } else {
        coil_native_rc(CTX, result, 1);
    }
    return refs[1] || refs[3] || refs[4];
}

int main(void) {
    const long max = 0x7fffffffffffffffL, min = -max - 1;
    return check(1, 1, 1, 4, 3, -1) || check(1, 1, 0, 4, 4, -1)
        || check(1, 0, -1, 4, 4, -1) || check(0, 1, 0, 4, 0, 0)
        || check(1, 1, -1, 4, 0, 1) || check(1, 1, 2, 3, 0, 1)
        || check(1, 1, 1, 3, 3, -1)
        || access_case(1, 1, 1, 0, 4, 3, -1)
        || access_case(1, 1, 0, -1, 4, 4, -1)
        || access_case(1, 0, 1, 0, 4, 0, 0)
        || access_case(1, 1, 1, -1, 4, 0, 1)
        || access_case(1, 1, 1, 2, 3, 0, 1)
        || arithmetic(ratio, 1, -8, 2, 3, -1, 0) || arithmetic(ratio, 1, 8, 2, 4, -1, 0)
        || arithmetic(ratio, 0, 8, 0, 4, -1, 0) || arithmetic(ratio, 1, 8, 0, 0, 1, 2)
        || arithmetic(ratio, 1, min, -1, 0, 1, 1) || arithmetic(ratio, 1, max, 1, 0, 2, 1)
        || arithmetic(powered, 1, 0, 0, 4, -1, 0)
        || arithmetic(powered, 1, -2, 63, 3, -1, 0)
        || arithmetic(powered, 1, -1, max, 3, -1, 0)
        || arithmetic(powered, 1, min, 1, 3, -1, 0)
        || arithmetic(powered, 0, 2, -1, 4, -1, 0)
        || arithmetic(powered, 1, 1, -1, 0, 1, 3)
        || arithmetic(powered, 1, max, 2, 0, 1, 1)
        || arithmetic(powered, 1, 2, 63, 0, 1, 1);
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
