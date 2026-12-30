extern long lookup_int(long, long, long, long);
extern double lookup_float(long, double, double, long);
extern _Bool lookup_bool(long, _Bool, _Bool, long);
extern long lookup_byte(long, long, long, long);

#ifdef SMALL
#define LENGTH 4
extern long lookup_pair(long, long, long, long);
#else
#define LENGTH 33
extern long table(long, long, long);
extern double weights(long, double, long);
extern _Bool mask(long, _Bool, long);
extern long octets(long, long, long);

#endif

static long trapped = -1;
#define CTX ((long)&trapped)

long report_panic(long ctx, long reason, long site) {
    if (ctx != CTX || reason != 5 || trapped != -1) __builtin_trap();
    trapped = site;
    return 123;
}

int main(void) {
    for (long i = 0; i < LENGTH; ++i) {
#ifndef SMALL
        long j = i % 3;
        if (table(CTX, 99, i) != (j == 0 ? -77 : j == 1 ? 99 : 45)) return 9;
        double f = weights(CTX, -2.5, i);
        if (f != (j == 0 ? -0.0 : j == 1 ? -2.5 : 1.25) ||
            (j == 0 && !__builtin_signbit(f))) return 10;
        if (mask(CTX, 0, i) != (j == 0) || mask(CTX, 1, i) != (j != 2)) return 11;
        if (octets(CTX, 7, i) != (j == 0 ? 255 : j == 1 ? 7 : 0)) return 12;
#endif
        if (lookup_int(CTX, -42, 55, i) != (i % 2 ? 55 : -42)) return 1;
        if (lookup_byte(CTX, 255, 1, i) != (i % 2 ? 1 : 255)) return 2;
        if (lookup_bool(CTX, 0, 1, i) != i % 2) return 3;
        if (lookup_float(CTX, -0.25, 1.5, i) != (i % 2 ? 1.5 : -0.25)) return 4;
    }
    if (trapped != -1 || !__builtin_signbit(lookup_float(CTX, -0.0, 1.5, 2))) return 5;
    if (lookup_int(CTX, 1, 2, -1) || trapped != 0) return 6;
    trapped = -1;
    if (lookup_float(CTX, 1, 2, LENGTH) || trapped != 1) return 7;
    trapped = -1;
    if (lookup_bool(CTX, 1, 1, 0x7fffffffffffffffL) || trapped != 2) return 8;
    trapped = -1;
    if (lookup_byte(CTX, 1, 2, LENGTH) || trapped != 3) return 13;
    trapped = -1;
#ifdef SMALL
    if (lookup_pair(CTX, 8, 9, 0) != 8 || lookup_pair(CTX, 8, 9, 1) != 9) return 17;
    return lookup_pair(CTX, 8, 9, 2) || trapped != 4;
#else
    if (table(CTX, 99, -1) || trapped != 4) return 14;
    trapped = -1;
    if (weights(CTX, 1.25, 33) || trapped != 5) return 15;
    trapped = -1;
    if (mask(CTX, 1, -1) || trapped != 6) return 16;
    trapped = -1;
    return octets(CTX, 7, 33) || trapped != 7;
#endif
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
