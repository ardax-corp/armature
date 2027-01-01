// The compiler uses a regular constructor when borrowed children escape in
// its result. This host knows the result dies at the end of the region.
#include "../adapters/region.h"
typedef uintptr_t word;
extern word *hold(word *, word *, word *, word);
extern word held_value(word *, word *);

enum { words = 9 };
static struct arm_region region;
static word storage[2 * words + 1], panic, failures, parents, releases;
// Two caller-owned Child instances. Track one reference in each header.
static word a[words] = {0x100000002UL, 1, 0x100000100UL, 10};
static word b[words] = {0x100000002UL, 1, 0x100000100UL, 20};

word *coil_native_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != &panic || panic || data || kind != 3 || count != 4 ||
        extra != ((0xa6UL << 32) | 2)) __builtin_trap();
    word *p = arm_region_instance(&region, kind, 0, count, extra);
    if (!p) panic = 2;
    return p;
}

word coil_native_rc(void *ctx, word handle, word action) {
    word *p = (word *)handle;
    if (ctx != &panic || action > 1) __builtin_trap();
    if (p == storage || p == storage + words) {
        if (action || panic || p[0] != 0xffffffff00000002UL) __builtin_trap();
        ++parents;
    } else {
        if (p != a && p != b) __builtin_trap();
        if (action) {
            if ((p[0] >> 32) <= 1) __builtin_trap();
            p[0] -= 1UL << 32;
            ++releases;
        } else {
            if (panic) __builtin_trap();
            p[0] += 1UL << 32;
        }
    }
    return 0;
}

word product_bail(word *ctx, word reason, word site) {
    if (ctx != &panic || panic != 2 || reason || site) __builtin_trap();
    ++failures;
    return 0;
}

int main(void) {
    for (word i = 0; i <= 2 * words; ++i) storage[i] = ~0UL;
    for (word fit = 0; fit <= 2; ++fit) {
        // Leave the first or second allocation one byte short, then fit both.
        word bytes = fit == 2 ? 2 * words * 8 : (fit + 1) * words * 8 - 1;
        region = arm_region_init(storage, bytes);
        word start = region.next;
        panic = failures = parents = releases = 0;
        word *first = hold(&panic, a, b, 5);
        if (!fit) {
            if (first || parents || region.next != start) return 1;
        } else {
            if (first != storage || panic || held_value(&panic, first) != 45 ||
                a[0] >> 32 != 3 || b[0] >> 32 != 2) return 2;
            word *second = hold(&panic, b, b, 7);
            if (fit == 1) {
                if (second || a[0] >> 32 != 3 || b[0] >> 32 != 2) return 3;
            } else if (second != storage + words || panic ||
                       held_value(&panic, second) != 67 || b[0] >> 32 != 5) return 4;
        }
        if (panic != (fit < 2 ? 2UL : 0UL) || failures != (fit < 2) ||
            parents != fit || region.next != start + fit * words * 8) return 5;
        // A failed constructor must not prevent draining earlier instances.
        if (arm_region_drain(start, region.next, &panic, coil_native_rc) != fit * 3 ||
            releases != fit * 3 || a[0] >> 32 != 1 || b[0] >> 32 != 1) return 6;
        for (word i = 0; i < fit; ++i) {
            word *p = storage + i * words;
            if (p[3] || p[4] != 5 + 2 * i || p[5] || p[6]) return 7;
        }
        if (arm_region_drain(start, region.next, &panic, coil_native_rc) ||
            releases != fit * 3 || storage[2 * words] != ~0UL) return 8;
    }
    // A nested scope may rewind onto the same slots while its caller
    // continues to read the outer object and hold the original children.
    region = arm_region_init(storage, 2 * words * sizeof(word));
    word start = region.next;
    word *outer = hold(&panic, a, b, 5);
    word mark = region.next;
    for (word i = 0; i < 3; ++i) {
        word *inner = hold(&panic, a, a, i);
        if ((word)inner != mark || panic || held_value(&panic, inner) != 30 + i) return 9;
        if (arm_region_drain(mark, region.next, &panic, coil_native_rc) != 3 ||
            a[0] >> 32 != 3 || b[0] >> 32 != 2 || held_value(&panic, outer) != 45) return 10;
        region.next = mark;
    }
    if (arm_region_drain(start, mark, &panic, coil_native_rc) != 3 ||
        a[0] >> 32 != 1 || b[0] >> 32 != 1 || panic) return 11;
    return 0;
}
