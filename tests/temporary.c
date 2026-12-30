extern long lookup_int(long, long, long, long);
extern double lookup_float(long, double, double, long);
extern _Bool lookup_bool(long, _Bool, _Bool, long);
extern long lookup_byte(long, long, long, long);

static long trapped = -1;
#define CTX ((long)&trapped)

long report_panic(long ctx, long reason, long site) {
    if (ctx != CTX || reason != 5 || trapped != -1) __builtin_trap();
    trapped = site;
    return 123;
}

int main(void) {
    for (long i = 0; i < 33; ++i) {
        if (lookup_int(CTX, -42, 55, i) != (i % 2 ? 55 : -42)) return 1;
        if (lookup_byte(CTX, 255, 1, i) != (i % 2 ? 1 : 255)) return 2;
        if (lookup_bool(CTX, 0, 1, i) != i % 2) return 3;
        if (lookup_float(CTX, -0.25, 1.5, i) != (i % 2 ? 1.5 : -0.25)) return 4;
    }
    if (trapped != -1 || !__builtin_signbit(lookup_float(CTX, -0.0, 1.5, 32))) return 5;
    if (lookup_int(CTX, 1, 2, -1) || trapped != 0) return 6;
    trapped = -1;
    if (lookup_float(CTX, 1, 2, 33) || trapped != 1) return 7;
    trapped = -1;
    if (lookup_bool(CTX, 1, 1, 0x7fffffffffffffffL) || trapped != 2) return 8;
    trapped = -1;
    return lookup_byte(CTX, 1, 2, 33) || trapped != 3;
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
