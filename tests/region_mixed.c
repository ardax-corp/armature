#include "../adapters/region.h"
typedef uintptr_t word;
extern word *holder(word *, word, double, _Bool) __asm__("holder$region");

static word storage[18], panic;
static struct arm_region region;

word *coil_native_region_alloc(word *ctx, word kind, word data, word n, word extra) {
    if (ctx != &panic || data) __builtin_trap();
    word *p = arm_region_instance(&region, kind, 0, n, extra);
    if (!p) __builtin_trap();
    return p;
}

word coil_native_rc(void *ctx, word handle, word action) {
    if (ctx != &panic || !handle || action > 1) __builtin_trap();
    return 0;
}

word product_bail(word *ctx, word reason, word location) {
    (void)ctx; (void)reason; (void)location;
    __builtin_trap();
}
word child_bail(word *ctx, word reason, word location) {
    return product_bail(ctx, reason, location);
}
word queue_cleanup(word *ctx, word *owners, word count) {
    (void)ctx; (void)owners; (void)count;
    __builtin_trap();
}

int main(void) {
    for (word i = 0; i < 2; ++i) {
        region = arm_region_init(storage, sizeof(storage));
        word *p = holder(&panic, ~i, i ? -0.0 : 1.25, i);
        if (p != storage + 9 || p[3] != (word)storage || panic) return 1;
        if (storage[3] != ~i || storage[4] != (i ? 0x8000000000000000UL : 0x3ff4000000000000UL)
            || storage[5] != i) return 2;
    }
    return 0;
}
