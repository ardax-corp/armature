// freestanding Linux callers for the binary MIR fixtures
extern long branch_sum(long);
extern double weighted_total(long, double);

int main(void) {
    for (long i = -10; i <= 10; ++i) {
        double base = 1.5 * i;
        double expected = i > 0 ? base + (i + 17) : base;
        if (weighted_total(i, base) != expected) return 1;
    }
    return branch_sum(0) != 0 || branch_sum(1) != 1 || branch_sum(10) != 55;
}

#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
