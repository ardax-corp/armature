// The middle object has five aliases of one child. Once it is complete,
// even failure to reserve the outer object requires draining its fields.
#include "../adapters/region.h"
typedef uintptr_t word;
extern word *build(word *, word) __asm__("build$region");
extern word visit(word *, word *);

enum { middle = 9, outer = middle + 17, capacity = outer + 9 };
static word storage[capacity], panic, site, owners[3];
static struct arm_region region;

word *coil_native_region_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != &panic || panic || data) __builtin_trap();
    word *p = arm_region_instance(&region, kind, 0, count, extra);
    if (!p) panic = 2;
    return p;
}

word coil_native_rc(void *ctx, word handle, word action) {
    word *p = (word *)handle;
    if (ctx != &panic || action > 1 || p[0] != 0xffffffff00000002UL ||
        !p[1] || p[1] > 3) __builtin_trap();
    word *count = &owners[p[1] - 1];
    if (action) {
        if (!*count) __builtin_trap();
        --*count;
    } else {
        if (panic) __builtin_trap();
        ++*count;
    }
    return 0;
}

word product_bail(word *ctx, word reason, word location) {
    if (ctx != &panic || panic != 2 || reason || location != 2) __builtin_trap();
    ++site;
    return 0;
}

int main(void) {
    word sum = 0;
    for (word trial = 0; trial <= 10; ++trial) {
        word success = trial != 0;
        panic = site = 0;
        for (word i = 0; i < 3; ++i) owners[i] = 0;
        region = arm_region_init(storage, sizeof(storage) - 1 + success);
        word mark = region.next;
        word *p = build(&panic, success ? trial - 1 : 42);
        if (owners[0] != 5 || owners[1] != 1 || owners[2] != success) return 1;
        if (success) {
            if (panic || site || p != storage + outer || region.next != region.end ||
                p[3] != (word)(storage + middle)) return 2;
            sum += visit(&panic, p);
            if (panic) return 6;
        } else if (p || panic != 2 || site != 1 || region.next != (word)(storage + outer)) return 3;
        word *slots = storage + middle + 7;
        for (word i = 0; i < 5; ++i) if (slots[i] != mark) return 4;
        if (arm_region_drain(mark, region.next, &panic, coil_native_rc) != 5 + success ||
            owners[0] || owners[1] != 1 - success || owners[2] != success) return 5;
        for (word i = 0; i < 5; ++i) if (slots[i]) return 6;
    }
    return sum == 45 ? 0 : 7;
}
