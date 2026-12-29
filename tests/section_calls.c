// freestanding Linux callers for the binary MIR fixtures
extern long branch_sum(long);
extern double weighted_total(long, double);

// A separately compiled caller can bind weighted_pick to this C definition.
double select_amount(_Bool yes, double amount, long delta) {
    return yes ? amount + (double)delta : amount;
}

// Deterministic clock shims expose dropped, reordered or speculative calls.
extern long read_elapsed(long);
extern long read_wall(_Bool);
extern long delay_for(long);
static long ticks, wall_reads, slept, before_sleep;
long test_sleep(long millis) {
    before_sleep = ticks;
    slept += millis;
    return 0;
}

long test_mono(void) {
    ++ticks;
    return ticks * ticks;
}

long test_wall(void) {
    ++wall_reads;
    return 1718000000000000000L;
}

extern long wrap_mix(long, long);
extern _Bool fits_product(long, long);
extern long guarded_wrap(long, long);
extern double square_root(double);

#ifdef CROSS_ENTRY
extern _Noreturn void finish(int);
#else
#include <stdlib.h>
#include <stdio.h>
#define finish _Exit
#endif

static int expecting_overflow;
long numeric_trap(long reason, long site) {
    // Only the ordinary add after wrapping_add may trap.
    finish(expecting_overflow && reason == 1 && site == 3 ? 0 : 7);
}

int main(void) {
    if (read_elapsed(7) != 12 || ticks != 3) return 10;
    if (read_elapsed(-2) != 9 || ticks != 6) return 11;
    if (read_wall(0) != 0 || wall_reads != 0) return 12;
    if (read_wall(1) != 1718000000000000000L || wall_reads != 1) return 13;
    if (delay_for(42) != 15 || before_sleep != 7 || ticks != 8 || slept != 42) return 14;
    for (long i = -10; i <= 10; ++i) {
        double base = 1.5 * i;
        double expected = i > 0 ? base + (i + 17) : base;
        double actual = weighted_total(i, base);
        if (actual != expected) return 1;
#ifndef CROSS_ENTRY
        printf("%ld\n", (long)(actual * 2));
#endif
    }
    if (branch_sum(0) != 0 || branch_sum(1) != 1 || branch_sum(10) != 55) return 2;
    const long max = 0x7fffffffffffffffL, min = -max - 1;
    const long values[] = {min, min + 1, -3037000500L, -2, -1, 0, 1, 2,
                           3037000499L, 3037000500L, max - 1, max};
    for (unsigned i = 0; i < sizeof values / sizeof *values; ++i) {
        for (unsigned j = 0; j < sizeof values / sizeof *values; ++j) {
            long x = values[i], y = values[j], product;
            unsigned long a = x, b = y;
            if ((unsigned long)wrap_mix(x, y) != -((a + b) * a) - b) return 3;
            if (fits_product(x, y) == __builtin_mul_overflow(x, y, &product)) return 4;
        }
    }
    if (square_root(6.25) != 2.5 || !__builtin_isnan(square_root(-1.0))
        || !__builtin_signbit(square_root(-0.0))) return 5;
    if (guarded_wrap(max, 1) != min + 1) return 6;
#ifndef CROSS_ENTRY
    if (fflush(stdout)) return 9;
#endif
    expecting_overflow = 1;
    (void)guarded_wrap(max - 1, 1);
    return 8;
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\n.globl finish\nfinish:\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\n.globl finish\nfinish:\nmov x8,#93\nsvc #0\n");
#endif
#endif
