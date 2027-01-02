// Calls the traced function and suspends it in a callee that overwrites
// every preserved register. Linked with an object or a JIT loader.
#include <stdint.h>

volatile int64_t trace_base;

__attribute__((noinline)) void trace_ready(void) { __asm__ volatile("" ::: "memory"); }
__attribute__((noinline)) void trace_stop(void) { __asm__ volatile("" ::: "memory"); }

// The debugger must restore the caller's registers from this frame.
__attribute__((noinline)) int64_t probe(int64_t total, int64_t rest) {
#if defined(__x86_64__)
    __asm__ volatile("mov $-1, %%rbx\nmov $-1, %%r12\nmov $-1, %%r13\nmov $-1, %%r14\nmov $-1, %%r15"
                     ::: "rbx", "r12", "r13", "r14", "r15");
#elif defined(__aarch64__)
#define CLEAR(r) __asm__ volatile("mov " #r ", #-1" ::: #r)
    CLEAR(x19); CLEAR(x20); CLEAR(x21); CLEAR(x22); CLEAR(x23);
    CLEAR(x24); CLEAR(x25); CLEAR(x26); CLEAR(x27); CLEAR(x28);
#elif defined(__riscv)
#define CLEAR(r) __asm__ volatile("li " #r ", -1" ::: #r)
    CLEAR(s1); CLEAR(s2); CLEAR(s3); CLEAR(s4); CLEAR(s5); CLEAR(s6);
    CLEAR(s7); CLEAR(s8); CLEAR(s9); CLEAR(s10); CLEAR(s11);
#endif
    trace_stop();
    return rest - 2 * total;
}

int64_t probe_address(void) { return (int64_t)(intptr_t)probe; }

static int64_t expected(int64_t x, int64_t y) {
    int64_t total = 42 * x + x, rest = total;
    for (int64_t i = 1; i <= 32; ++i) rest += y ^ i;
    total ^= y;
    total += y - 2 * total;
    total = total < 0 ? -total : total * 3;
    return (rest - 2 * total) + total + rest;
}

// One input for each arm of the branch.
__attribute__((noinline)) int64_t run_trace(int64_t entry) {
    int64_t (*follow)(int64_t, int64_t) = (int64_t (*)(int64_t, int64_t))(intptr_t)entry;
    trace_base = entry;
    trace_ready();
    return follow(3, 5) == expected(3, 5) && follow(-4, 9) == expected(-4, 9);
}

#ifndef JIT
extern int64_t follow(int64_t, int64_t);
int main(void) { return !run_trace((int64_t)(intptr_t)follow); }
#endif
