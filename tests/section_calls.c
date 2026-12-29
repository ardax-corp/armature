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

// Exercise every alignment with high bits set in both operands. Compare
// bytes individually so the reference never makes an unaligned typed access.
typedef unsigned long (*exchange_fn)(unsigned long, unsigned long);
extern unsigned long exchange8(unsigned long, unsigned long);
extern unsigned long exchange16(unsigned long, unsigned long);
extern unsigned long exchange32(unsigned long, unsigned long);
extern unsigned long exchange64(unsigned long, unsigned long);

extern unsigned long read_after_write(unsigned long, unsigned long, unsigned long);

static int check_memory(void) {
    exchange_fn ops[] = {exchange8, exchange16, exchange32, exchange64};
    unsigned char bytes[24];
    unsigned long value = 0xfe0123456789abcdUL;
    for (unsigned i = 0; i < 4; ++i) {
        unsigned size = 1u << i;
        for (unsigned p = 1; p <= 8; ++p) {
            for (unsigned j = 0; j < sizeof bytes; ++j) bytes[j] = 0x80 + j;
            unsigned long old = 0;
            for (unsigned j = 0; j < size; ++j)
                old |= (unsigned long)bytes[p + j] << (8 * j);
            if (ops[i]((unsigned long)(bytes + p), value) != old) return 1;
            for (unsigned j = 0; j < sizeof bytes; ++j) {
                unsigned char expected = j >= p && j < p + size
                    ? value >> (8 * (j - p)) : 0x80 + j;
                if (bytes[j] != expected) return 1;
            }
        }
    }
    unsigned long p = (unsigned long)(bytes + 1);
    return read_after_write(p, p + 1, value) != 0x456789abUL;
}

int main(void) {
    if (check_memory()) return 10;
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
