// Handles 1 and 2 denote boolean vectors. Handles 3 and 4 are the
// candidate results. Each argument position transfers one owner.
extern long pick(long, long, long, long, long, long) __asm__("pick$own");
static long refs[5], site, queued, snapshot[4], left_length, first;
#define CTX ((long)refs)

long coil_native_len(long handle) {
    if (handle < 1 || handle > 2 || refs[handle] != 1) __builtin_trap();
    return handle == 1 ? left_length : 2;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || i < 0 || i >= coil_native_len(handle)) __builtin_trap();
    return handle == 1 ? first : i;
}

long coil_native_rc(long ctx, long handle, long how) {
    if (ctx != CTX || how != 1 || handle < 1 || handle > 4 || !refs[handle]) __builtin_trap();
    --refs[handle];
    return 0;
}

long report_panic(long ctx, long reason, long id) {
    if (ctx != CTX || reason != 5 || site != -1) __builtin_trap();
    site = id;
    return 0;
}

long queue_cleanup(long ctx, const long *words, long n) {
    if (ctx != CTX || n != 4 || site < 0 || queued++) __builtin_trap();
    for (long i = 0; i < n; ++i) snapshot[i] = words[i];
    return 0;
}

static int check(long len, long condition, long i, long b, long expected, long failure) {
    first = condition;
    left_length = len;
    queued = 0;
    site = -1;
    refs[1] = refs[2] = refs[3] = 1;
    ++refs[b];
    long result = pick(CTX, 1, 2, i, 3, b);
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

int main(void) {
    return check(1, 1, 1, 4, 3, -1) || check(1, 1, 0, 4, 4, -1)
        || check(1, 0, -1, 4, 4, -1) || check(0, 1, 0, 4, 0, 0)
        || check(1, 1, -1, 4, 0, 1) || check(1, 1, 2, 3, 0, 1)
        || check(1, 1, 1, 3, 3, -1);
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
