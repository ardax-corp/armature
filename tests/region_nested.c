// Three allocations in one region. The constructor borrows no heap handles
// and needs neither a heap allocation fallback nor a deferred cleanup queue.
#include "../adapters/region.h"
typedef uintptr_t word;
extern word *hold_local(word *, word) __asm__("hold_local$region");
extern word held_value(word *, word *);

enum { words = 9, capacity = 3 * words };
static struct arm_region region;
static word storage[capacity + 1], panic, attempts, failures, site;
static word retains[3], releases[3];

word *coil_native_region_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != &panic || panic || data || kind != 3 || attempts >= 3) __builtin_trap();
    if (attempts < 2) {
        if (count != 1 || extra != 0x100000001UL) __builtin_trap();
    } else if (count != 4 || extra != 0xa600000002UL) __builtin_trap();
    ++attempts;
    word *p = arm_region_instance(&region, kind, 0, count, extra);
    if (!p) panic = 2;
    return p;
}

word coil_native_rc(void *ctx, word handle, word action) {
    if (ctx != &panic || panic || action > 1) __builtin_trap();
    for (word i = 0; i < 3; ++i) {
        word *p = storage + i * words;
        if (handle == (word)p) {
            if (p[0] != 0xffffffff00000002UL) __builtin_trap();
            if (action) ++releases[i]; else ++retains[i];
            return 0;
        }
    }
    __builtin_trap();
}

word product_bail(word *ctx, word reason, word location) {
    if (ctx != &panic || panic != 2 || reason) __builtin_trap();
    ++failures;
    site = location;
    return 0;
}

int main(void) {
    word sum = 0;
    for (word trial = 0; trial < 13; ++trial) {
        // Fail each allocation by one byte, then run the source loop.
        word fit = trial < 3 ? trial : 3;
        word size = fit == 3 ? capacity * 8 : (fit + 1) * words * 8 - 1;
        word value = trial < 3 ? 42 : trial - 3;
        for (word i = 0; i <= capacity; ++i) storage[i] = ~0UL;
        for (word i = 0; i < 3; ++i) retains[i] = releases[i] = 0;
        panic = failures = attempts = 0;
        region = arm_region_init(storage, size);
        word start = region.next;
        word *p = hold_local(&panic, value);
        if (region.next != start + fit * words * 8) return 1;
        for (word i = fit * words; i <= capacity; ++i) if (storage[i] != ~0UL) return 2;
        for (word i = 0; i < fit && i < 2; ++i) {
            word *child = storage + i * words;
            if (child[1] != 1 || child[3] != value) return 3;
        }
        if (fit < 3) {
            if (p || panic != 2 || attempts != fit + 1 || failures != 1 || site != fit) return 4;
            for (word i = 0; i < 3; ++i) if (retains[i] != (i < fit) || releases[i]) return 5;
            if (arm_region_drain(start, region.next, &panic, coil_native_rc)) return 6;
            continue;
        }
        if (panic || failures || attempts != 3 || p != storage + 2 * words ||
            p[1] != 2 || p[3] != (word)storage || p[4] != value ||
            p[5] != (word)(storage + words) || p[6] != p[3]) return 7;
        sum += held_value(&panic, p);
        // The parent copies both children and takes the first child's
        // original owner for its last field. Only the second local drops.
        if (panic || retains[0] != 2 || retains[1] != 2 || retains[2] != 1 ||
            releases[0] || releases[1] != 1 || releases[2]) return 8;
        if (arm_region_drain(start, region.next, &panic, coil_native_rc) != 3 ||
            releases[0] != 2 || releases[1] != 2 || releases[2] ||
            p[3] || p[4] != value || p[5] || p[6]) return 9;
    }
    return sum == 180 ? 0 : 10;
}
