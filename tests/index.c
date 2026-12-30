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
#ifdef UNWIND
static long rows[2], cube[1], other[1] = {11};
#endif
#define INPUT (long)&reads, (long)data

long coil_native_len(long handle) {
#ifdef UNWIND
    if (handle == (long)rows) return 2;
    if (handle == (long)other) return 1;
    if (handle == (long)cube) return 1;
#endif
    return handle == (long)data ? length : 0;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != (long)&reads || i < 0 || i >= coil_native_len(handle))
        __builtin_trap();
    ++reads;
    return ((long *)handle)[i];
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
extern long read_text(long, long, long);
extern long read_row(long, long, long);
extern long head_or(long, long, long, long);
extern long pick_column(long, long, long, _Bool);
extern long probe_row(long, long, long, long);
extern long adjacent(long, long, long, long);
extern long across(long, long, long, long);
extern long last_cell(long, long, long);
extern long cell(long, long, long, long);
extern long size_row(long, long, long);
extern long deep(long, long, long, long, long);
extern long name_at(long, long, long, long);
static long panics, retained, retains, expected_reads;
long coil_native_rc(long context, long word, long how) {
    if (context != (long)&reads || how || reads != expected_reads) __builtin_trap();
    ++retains;
    retained = word;
    return 0; // The retained handle must survive this call.
}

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
    if (panics) return 17;
    reads = 0;
    data[1] = 0x1234567812345678L;
    expected_reads = 1;
    if (read_text(INPUT, 1) != data[1] || retained != data[1] || retains != 1) return 12;
    expected_reads = 2;
    if (read_row(INPUT, 2) != data[2] || retained != data[2] || retains != 2) return 13;
    if (read_text(INPUT, -1) || reason != 5 || site != 0 || panics != 1) return 14;
    if (read_row(INPUT, 3) || reason != 5 || site != 1 || panics != 2) return 15;
    if (retains != 2 || reads != 2) return 16;
    rows[1] = (long)data;
    cube[0] = (long)rows;
    long ctx = (long)&reads;
    reads = panics = 0;
    if (cell(ctx, (long)rows, 1, 2) != data[2] || reads != 2) return 18;
    if (size_row(ctx, (long)rows, 1) != 3 || reads != 3) return 19;
    if (deep(ctx, (long)cube, 0, 1, 1) != data[1] || reads != 6 || retains != 2) return 20;
    expected_reads = 8;
    if (name_at(ctx, (long)rows, 1, 1) != data[1] || retains != 3 || retained != data[1]) return 21;
    if (panics || cell(ctx, (long)rows, 2, 0) || site != 2 || reads != 8) return 22;
    if (cell(ctx, (long)rows, 1, -1) || site != 3 || reads != 9) return 23;
    if (deep(ctx, (long)cube, 0, 2, 1) || site != 6 || reads != 10) return 24;
    if (deep(ctx, (long)cube, 0, 1, 3) || site != 7 || reads != 12) return 25;
    if (name_at(ctx, (long)rows, 1, 3) || site != 9 || reads != 13) return 26;
    if (reason != 5 || panics != 5 || retains != 3) return 27;
    rows[0] = (long)other;
    data[0] = 2;
    data[1] = 5;
    reads = panics = 0;
    if (adjacent(ctx, (long)rows, 1, 0) != 7 || reads != 3) return 28;
    if (last_cell(ctx, (long)rows, 1) != 255 || reads != 5) return 29;
    if (across(ctx, (long)rows, 1, 0) != 18 || reads != 10 || panics) return 30;
    if (adjacent(ctx, (long)rows, 0, 0) || reason != 5 || site != 12 || reads != 12) return 31;
    data[1] = 0x7fffffffffffffffL;
    if (adjacent(ctx, (long)rows, 1, 0) || reason != 1 || site != 14 || reads != 15) return 32;
    length = 0;
    if (last_cell(ctx, (long)rows, 1) || reason != 5 || site != 16 || reads != 16) return 33;
    if (panics != 3 || retains != 3) return 34;
    reads = panics = 0;
    if (head_or(ctx, (long)rows, 1, -42) != -42 || reads != 1) return 35;
    length = 3;
    data[0] = 3;
    data[1] = 0;
    if (head_or(ctx, (long)rows, 1, -42) != 3 || reads != 3) return 36;
    if (pick_column(ctx, (long)rows, 0, 1) != 11 || reads != 5 || panics) return 37;
    if (pick_column(ctx, (long)rows, 0, 0) || reason != 5 || site != 28 || reads != 6) return 38;
    if (probe_row(ctx, (long)rows, 1, 100) != 1 || reads != 9) return 39;
    if (probe_row(ctx, (long)rows, 1, 0) != -1 || reads != 10) return 40;
    data[1] = 8;
    if (probe_row(ctx, (long)rows, 1, 3) != -1 || reads != 14) return 41;
    if (probe_row(ctx, (long)rows, 1, 4) || reason != 5 || site != 31 || reads != 18) return 42;
    if (probe_row(ctx, (long)rows, 2, 0) || reason != 5 || site != 30 || reads != 18) return 43;
    if (panics != 3 || retains != 3) return 44;
    panics = 0;
    if (read_float(INPUT, 3) != 0.0 || panics != 1 || reason != 5 || site != 1) return 10;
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
