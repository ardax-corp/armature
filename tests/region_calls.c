// A direct child call returns one owner. The first is copied into the
// parent and released locally. The second moves directly into its slot.
#include "../adapters/region.h"
typedef uintptr_t word;
#ifdef BRANCH
extern word *assemble(word *, word, word, _Bool) __asm__("assemble$region");
enum { failure_trials = 6, child_site = 4, checksum = 157 };
#else
extern word *assemble(word *, word, word) __asm__("assemble$region");
enum { failure_trials = 3, child_site = 3, checksum = 2026 };
#endif
extern word held_value(word *, word *);

enum { words = 9, capacity = 3 * words };
static struct arm_region region;
static word arena[capacity + 1], panic, fit, attempts, reports, queued, parent_site;
static word retains[3], releases[3], pending[2];

word *coil_native_region_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != &panic || panic || data || kind != 3 || attempts >= 3) __builtin_trap();
    if (attempts < 2) {
        if (count != 1 || extra != 0x100000001UL) __builtin_trap();
    } else if (count != 3 || extra != 0x2600000002UL) __builtin_trap();
    ++attempts;
    word *p = arm_region_instance(&region, kind, 0, count, extra);
    if (!p) panic = 2;
    return p;
}

word coil_native_rc(void *ctx, word handle, word action) {
    if (ctx != &panic || action > 1 || (panic && (!queued || !action))) __builtin_trap();
    for (word i = 0; i < 3; ++i) {
        word *p = arena + i * words;
        if (handle == (word)p) {
            if (p[0] != 0xffffffff00000002UL) __builtin_trap();
            if (action) ++releases[i]; else ++retains[i];
            return 0;
        }
    }
    __builtin_trap();
}

// A failed child reports its allocation before the parent call site.
// In a separate object its only allocation starts a new site table at 0.
#ifdef SPLIT
word child_bail(word *ctx, word reason, word location) {
    if (ctx != &panic || panic != 2 || reason || queued || reports ||
        fit >= 2 || attempts != fit + 1 || location != 0) __builtin_trap();
    ++reports;
    return 0;
}
#endif

word product_bail(word *ctx, word reason, word location) {
    if (ctx != &panic || panic != 2 || reason || queued || attempts != fit + 1)
        __builtin_trap();
#ifdef SPLIT
    if (reports != (fit < 2) || location != parent_site) __builtin_trap();
#else
    if (location != (fit < 2 && !reports ? child_site : parent_site)) __builtin_trap();
#endif
    ++reports;
    return 0;
}

word queue_cleanup(word *ctx, word *owners, word count) {
    // The parent must include the last child on allocation failure, even
    // though its move needs no cleanup home in Coil's archive.
    if (ctx != &panic || panic != 2 || queued || !owners || count != 2 ||
        reports != (fit < 2 ? 2UL : 1UL)) __builtin_trap();
    for (word i = 0; i < count; ++i) {
        if (owners[i] != (i < fit ? (word)(arena + i * words) : 0)) __builtin_trap();
        pending[i] = owners[i];
    }
    ++queued;
    return 0;
}

int main(void) {
    word sum = 0;
    for (word trial = 0; trial < failure_trials + 10; ++trial) {
        // Leave each allocation one byte short, then run Coil's source loop.
        fit = trial < failure_trials ? trial % 3 : 3;
        word size = fit == 3 ? capacity * 8 : (fit + 1) * words * 8 - 1;
        word x = fit < 3 ? 5 : trial - failure_trials;
        word y = fit < 3 ? 12 : sum;
        for (word i = 0; i <= capacity; ++i) arena[i] = ~0UL;
        for (word i = 0; i < 3; ++i) retains[i] = releases[i] = 0;
        panic = attempts = reports = queued = 0;
        region = arm_region_init(arena, size);
        word start = region.next;
#ifdef BRANCH
        _Bool choose = fit < 3 ? trial < 3 : x < 5;
        parent_site = fit == 0 ? 0 : fit == 1 ? (choose ? 1 : 2) : 3;
        word *p = assemble(&panic, x, y, choose);
        if (!choose) y = x;
#else
        parent_site = fit;
        word *p = assemble(&panic, x, y);
#endif
        if (region.next != start + fit * words * 8) return 1;
        for (word i = fit * words; i <= capacity; ++i) if (arena[i] != ~0UL) return 2;
        for (word i = 0; i < 2 && i < fit; ++i) {
            word *child = arena + i * words;
            if (child[1] != 1 || child[3] != (i ? y : x)) return 3;
        }
        if (fit < 3) {
            if (p || panic != 2 || attempts != fit + 1 || queued != 1) return 4;
            for (word i = 0; i < 3; ++i) if (retains[i] != (i < fit) || releases[i]) return 5;
            for (word i = 0; i < fit; ++i) coil_native_rc(&panic, pending[i], 1);
            if (arm_region_drain(start, region.next, &panic, coil_native_rc)) return 6;
            for (word i = 0; i < 3; ++i) if (retains[i] != releases[i]) return 7;
            continue;
        }
        if (panic || attempts != 3 || reports || queued || p != arena + 2 * words ||
            p[1] != 2 || p[3] != (word)arena || p[4] != x || p[5] != (word)(arena + words)) return 8;
        sum += held_value(&panic, p);
        if (panic || retains[0] != 2 || retains[1] != 1 || retains[2] != 1 ||
            releases[0] != 1 || releases[1] || releases[2]) return 9;
        if (arm_region_drain(start, region.next, &panic, coil_native_rc) != 2 ||
            releases[0] != 2 || releases[1] != 1 || releases[2] || p[3] || p[4] != x || p[5])
            return 10;
    }
    return sum == checksum ? 0 : 11;
}
