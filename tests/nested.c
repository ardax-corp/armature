// 1 is the outer vector, 2 the argument, 3 a copy of a pinned argument,
// and 4 an unrelated previous element. The caller keeps the vector alive.
#ifdef TEXT_ROWS
#define replace write_text
#define owned write_text
#endif
extern long replace(long, long, long, long);
#ifndef TEXT_ROWS
extern long owned(long, long, long, long) __asm__("replace$own");
#endif
static long refs[5], copy, element, stores, panic, queued, transfer;
#define CTX ((long)refs)

#ifdef TEXT_ROWS
long coil_native_host(long ctx, long id, long layout, const long *args, long n) {
    if (ctx != CTX || id != 245 || layout || n != 1 || args[0] != 2 ||
        refs[2] != 2 + (element == 2)) __builtin_trap();
    // A compaction consumes the extra owner and returns a new one.
    if (!copy) return 2;
    --refs[2];
    ++refs[3];
    return 3;
}
#else
long coil_native_cow(long ctx, long value, long unique) {
    if (ctx != CTX || value != 2 || unique || !refs[2]) __builtin_trap();
    return copy ? 3 : 2;
}
#endif
long coil_native_rc(long ctx, long value, long how) {
    if (ctx != CTX || value < 1 || value > 4 || (how != 0 && how != 1)) __builtin_trap();
    refs[value] += how ? -1 : 1;
    if (refs[value] < 0) __builtin_trap();
    return 0;
}
long coil_native_len(long vector) {
    if (vector != 1 || !refs[1]) __builtin_trap();
    return 1;
}
long coil_native_store_index(long ctx, long vector, long i, long value) {
    if (ctx != CTX || vector != 1 || i || value != 2 + copy || !refs[value]) __builtin_trap();
    ++stores;
    coil_native_rc(ctx, value, 0);
    coil_native_rc(ctx, element, 1);
    element = value;
    return value;
}
long report_panic(long ctx, long reason, long site) {
    if (ctx != CTX || reason != 5 || site != transfer || panic++) __builtin_trap();
    return 0;
}
long queue_cleanup(long ctx, const long *words, long count) {
    if (ctx != CTX || panic != 1 || queued++ || count != transfer + 1 ||
        (transfer && words[0] != 1) || words[transfer] != 2 + copy) __builtin_trap();
    for (long i = 0; i < count; ++i) coil_native_rc(ctx, words[i], 1);
    return 0;
}
static int check(long old, long i) {
    stores = panic = queued = 0;
    element = old;
    refs[1] = 1 + transfer;
    refs[2] = 1;
    refs[3] = refs[4] = 0;
    ++refs[old];
    if ((transfer ? owned : replace)(CTX, 1, i, 2)) return 1;
    if (stores != !i || panic != !!i || queued != !!i) return 2;
    if (element != (i ? old : 2 + copy)) return 3;
    coil_native_rc(CTX, element, 1);
    return refs[1] != 1 || refs[2] != !transfer || refs[3] || refs[4];
}
int main(void) {
#ifndef TEXT_ROWS
    for (transfer = 0; transfer <= 1; ++transfer)
#endif
        for (copy = 0; copy <= 1; ++copy)
            if (check(4, 0) || check(2, 0) || check(4, -1) || check(2, 1)) return 1;
    return 0;
}
#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
