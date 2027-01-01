// Route only these known, destructor-free constructors into one region.
// All child handles are immortal and expire together with the parent.
#include "../adapters/region.h"
typedef uintptr_t word;
extern word *sample(word *, word, double, _Bool);
extern word *pair(word *, word *, word *);
extern word *record(word *, word *, word, _Bool);
extern word optional_x(word *, word *);

enum { header = 9, capacity = 3 * header + 9 };
static word storage[capacity + 1], panic, retains, failures, site;
static struct arm_region region;
static const word immortal = 0xffffffff00000002UL;
static const word guard = 0xabcdef0123456789UL;

word *coil_native_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != &panic || panic || kind != 3 || data) __builtin_trap();
    word *p = arm_region_instance(&region, kind, 0, count, extra);
    if (!p) {
        panic = 2;
        return 0;
    }
    // A panic during initialization must never expose uninitialized handles.
    word *fields = count <= 4 ? p + 3 : (word *)p[3];
    for (word i = 0; i < count; ++i)
        if (fields[i]) __builtin_trap();
    return p;
}

word coil_native_rc(word *ctx, word *object, word action) {
    if (ctx != &panic || panic || action || object[0] != immortal) __builtin_trap();
    ++retains;
    return 0;
}

word product_bail(word *ctx, word reason, word location) {
    if (ctx != &panic || panic != 2 || reason) __builtin_trap();
    ++failures;
    site = location;
    return 0;
}

static int refused(word expected_site, word used, word previous_retains) {
    if (panic != 2 || failures != 1 || site != expected_site || retains != previous_retains ||
        region.next != (word)(storage + used)) return 0;
    for (word i = used; i <= capacity; ++i)
        if (storage[i] != guard) return 0;
    return 1;
}

int main(void) {
    // One byte short at each allocation site, then an exact fit.
    const word sizes[] = {header * 8 - 1, 2 * header * 8 - 1, capacity * 8 - 1, capacity * 8};
    for (word trial = 0; trial < 4; ++trial) {
        panic = retains = failures = 0;
        for (word i = 0; i <= capacity; ++i) storage[i] = guard;
        region = arm_region_init(storage, sizes[trial]);
        word *p = sample(&panic, 42, -0.0, 1);
        if (!trial) {
            if (p || !refused(0, 0, 0)) return 1;
            continue;
        }
        if (p != storage || p[0] != immortal || p[1] != 1 || p[3] != 42 ||
            p[4] != 1UL << 63 || p[5] != 1 || retains != 1) return 2;
        word *q = pair(&panic, p, p);
        if (trial == 1) {
            if (q || !refused(1, header, 1)) return 3;
            continue;
        }
        if (q != p + header || q[0] != immortal || q[1] != 2 ||
            q[3] != (word)p || q[4] != (word)p || retains != 4) return 4;
        word *r = record(&panic, p, ~0UL, 1);
        if (trial == 2) {
            if (r || !refused(2, 2 * header, 4)) return 5;
            continue;
        }
        if (r != q + header || r[0] != immortal || r[1] != 3 ||
            r[3] != (word)(r + header) || r[4] != 9 || retains != 6) return 6;
        word *fields = r + header;
        if (fields[0] != (word)p || fields[8] != 1) return 7;
        for (word i = 1; i < 8; ++i) if (fields[i] != ~0UL) return 8;
        if (optional_x(&panic, (word *)fields[0]) != 42 || panic || failures ||
            region.next != region.end || storage[capacity] != guard) return 9;
    }
    return 0;
}
