// Test the driver boundary independently of Coil's private object layout.
#if !defined(CROSS_ENTRY) && !defined(UNWIND)
#include <setjmp.h>
static jmp_buf caught;
#endif

extern long read_int(long, long, long);
extern double read_float(long, long, long);
extern _Bool read_bool(long, long, long);
extern long read_byte(long, long, long);
extern long read_pair(long, long, long, long);

static long data[3], length = 3, reads;
static long reason, site;
#define INPUT (long)&reads, (long)data

long coil_native_len(long handle) {
    return handle == (long)data ? length : 0;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != (long)&reads || handle != (long)data || i < 0 || i >= length)
        __builtin_trap();
    ++reads;
    return data[i];
}

#ifdef CROSS_ENTRY
extern _Noreturn void finish(long);
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\n.globl finish\nfinish:\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\n.globl finish\nfinish:\nmov x8,#93\nsvc #0\n");
#endif
#endif

#ifdef UNWIND
static long panics;

long report_panic(long context, long code, long location) {
    if (context != (long)&reads) __builtin_trap();
    ++panics;
    reason = code;
    site = location;
    return 123; // The hook result must never become the function result.
}
#else
long bounds(long code, long location) {
    reason = code;
    site = location;
#ifdef CROSS_ENTRY
    finish(reason == 5 && site == 5 && reads == 1 ? 0 : 10);
#else
    longjmp(caught, 1);
#endif
}
#endif

#if !defined(CROSS_ENTRY) || defined(UNWIND)
static int fails(long i, long j, long expected_reason, long expected_site, long count) {
    reads = 0;
#ifdef UNWIND
    long before = panics;
    if (read_pair(INPUT, i, j) != 0 || panics != before + 1) return 1;
#else
    if (!setjmp(caught)) {
        (void)read_pair(INPUT, i, j);
        return 1;
    }
#endif
    return reason != expected_reason || site != expected_site || reads != count;
}
#endif

int main(void) {
    data[0] = -42;
    data[1] = 0;
    data[2] = 255;
    if (read_int(INPUT, 0) != -42 || read_byte(INPUT, 2) != 255) return 1;
    if (read_pair(INPUT, 0, 2) != 213) return 2;
    data[0] = 1;
    if (!read_bool(INPUT, 0) || read_bool(INPUT, 1)) return 3;
    data[1] = -0x7fffffffffffffffL - 1;
    if (!__builtin_signbit(read_float(INPUT, 1))) return 4;
    data[1] = 0x3ff8000000000000L;
    if (read_float(INPUT, 1) != 1.5) return 5;
#ifdef UNWIND
    if (panics || read_float(INPUT, 3) != 0.0 || reason != 5 || site != 1) return 10;
    if (read_bool(INPUT, -1) || reason != 5 || site != 2 || panics != 2) return 11;
#endif
#if defined(CROSS_ENTRY) && !defined(UNWIND)
    reads = 0;
    (void)read_pair(INPUT, 1, -1);
    return 6;
#else
    if (fails(-1, 0, 5, 4, 0) || fails(3, 1, 5, 4, 0)) return 6;
    if (fails(0, 3, 5, 5, 1) || fails(2, -1, 5, 5, 1)) return 7;
    data[1] = 0x7fffffffffffffffL;
    if (fails(0, 1, 1, 6, 2)) return 8;
    length = 0;
    return fails(0, 0, 5, 4, 0) ? 9 : 0;
#endif
}
