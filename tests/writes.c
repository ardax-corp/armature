extern long write_int(long, long, long, long);
extern long write_float(long, long, long, double);
extern long write_bool(long, long, long, _Bool);
extern long write_byte(long, long, long, long);
extern long swap(long, long, long, long);

static long data[2], stores, reads, trapped = -1;
#define CTX ((long)&stores)
#define INPUT CTX, (long)data

long coil_native_len(long handle) {
    if (handle != (long)data) __builtin_trap();
    return 2;
}

static void check(long ctx, long handle, long i) {
    if (ctx != CTX || handle != (long)data || (unsigned long)i >= 2) __builtin_trap();
}

long coil_native_index(long ctx, long handle, long i) {
    check(ctx, handle, i);
    ++reads;
    return data[i];
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    check(ctx, handle, i);
    ++stores;
    data[i] = value;
    return value;
}

long report_panic(long ctx, long reason, long site) {
    if (ctx != CTX || reason != 5 || trapped != -1) __builtin_trap();
    trapped = site;
    return 123;
}

int main(void) {
    if (write_int(INPUT, 0, -9) || data[0] != -9) return 1;
    if (write_float(INPUT, 1, -0.0) || data[1] != (-0x7fffffffffffffffL - 1)) return 2;
    if (write_bool(INPUT, 0, 1) || data[0] != 1) return 3;
    if (write_byte(INPUT, 1, 255) || data[1] != 255) return 4;
    if (swap(INPUT, 0, 1) || data[0] != 255 || data[1] != 1) return 5;
    if (trapped != -1 || stores != 6 || reads != 2) return 6;
    if (write_int(INPUT, -1, 5) || trapped != 0) return 7;
    trapped = -1;
    if (write_float(INPUT, 2, 0.25) || trapped != 1) return 8;
    trapped = -1;
    if (write_bool(INPUT, -1, 0) || trapped != 2) return 9;
    trapped = -1;
    if (write_byte(INPUT, 0x7fffffffffffffffL, 1) || trapped != 3) return 10;
    trapped = -1;
    if (swap(INPUT, 1, 2) || trapped != 5 || reads != 3) return 11;
    return stores != 6 || data[0] != 255 || data[1] != 1;
}
#ifdef CROSS_ENTRY
#if defined(__riscv)
__asm__(".text\n.globl _start\n_start:\ncall main\nli a7,93\necall\n");
#elif defined(__aarch64__)
__asm__(".text\n.globl _start\n_start:\nbl main\nmov x8,#93\nsvc #0\n");
#endif
#endif
