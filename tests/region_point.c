// The fixture links only the region hook. A heap allocation is a link error.
#include "../adapters/region.h"
typedef uintptr_t word;
extern word *make_point(word *, word, word) __asm__("point$region");
extern word point_value(word *, word *);

static struct arm_region region;
static word panic, retains, failures;
static word storage[18];

word *coil_native_region_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != &panic || panic || data || kind != 3 || count != 6 ||
        extra != ((0x555UL << 32) | 1)) __builtin_trap();
    word *p = arm_region_instance(&region, kind, 0, count, extra);
    if (!p) panic = 2;
    return p;
}

word coil_native_rc(word *ctx, word *p, word action) {
    if (ctx != &panic || panic || action || p != storage ||
        p[0] != 0xffffffff00000002UL) __builtin_trap();
    ++retains;
    return 0;
}

word product_bail(word *ctx, word reason, word site) {
    if (ctx != &panic || panic != 2 || reason || site) __builtin_trap();
    ++failures;
    return 0;
}

int main(void) {
    const word size = 136;
    for (word i = 0; i < 18; ++i) storage[i] = ~0UL;
    region = arm_region_init(storage, size - 1);
    if (make_point(&panic, 3, 5) || panic != 2 || failures != 1 || retains ||
        region.next != (word)storage) return 1;
    for (word i = 0; i < 18; ++i) if (storage[i] != ~0UL) return 2;

    panic = 0;
    word n = 0;
    for (word i = 0; i < 10; ++i) {
        region = arm_region_init(storage, size);
        word *p = make_point(&panic, i, n);
        if (p != storage || panic || retains != i + 1 || region.next != region.end ||
            p[1] != 1 || p[2] != 1 || p[3] != (word)(p + 7) ||
            p[4] != 6 || p[5] != 0 || p[6] != 0x555 || storage[17] != ~0UL) return 3;
        for (word j = 0; j < 6; ++j) if (p[7 + j] != (j % 2 ? n : i)) return 4;
        word value = point_value(&panic, p);
        if (panic || value != i + n) return 5;
        n += value;
    }
    return n == 1013 && failures == 1 ? 0 : 6;
}
