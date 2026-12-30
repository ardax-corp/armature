// Format 35 runtime double. The helper supplies zeroed instance storage.
// A failing allocation returns no usable handle and must not gain owners.
typedef unsigned long word;
extern word *sample(word *, word, double, _Bool);
extern word *pair(word *, word *, word *);
extern word *record(word *, word *, word, _Bool);

static word context[1], objects[3][7], slots[9], owners[3], failures, site;
static word stop;
word *coil_native_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != context || kind != 3 || data || *ctx) __builtin_trap();
    word type = (unsigned)extra;
    word kinds = extra >> 32;
    if (!((type == 1 && count == 3 && kinds == 21) ||
          (type == 2 && count == 2 && kinds == 10) ||
          (type == 3 && count == 9 && kinds == 87382))) __builtin_trap();
    if (stop) {
        *ctx = 2;
        return 0;
    }
    word *result = objects[type - 1];
    if (count > 4) result[3] = (word)slots;
    return result;
}
word coil_native_rc(word *ctx, word *object, word action) {
    if (ctx != context || *ctx || action) __builtin_trap();
    for (word i = 0; i < 3; ++i) {
        if (object == objects[i]) {
            ++owners[i];
            return 0;
        }
    }
    __builtin_trap();
}
word product_bail(word *ctx, word reason, word location) {
    if (ctx != context || !*ctx || reason) __builtin_trap();
    ++failures;
    site = location;
    return 0;
}
int main(void) {
    word *p = sample(context, ~0UL, -0.0, 1);
    if (p != objects[0] || p[3] != ~0UL || p[4] != 1UL << 63 ||
        p[5] != 1 || owners[0] != 1) return 1;
    word *q = pair(context, p, p);
    if (q != objects[1] || q[3] != (word)p || q[4] != (word)p ||
        owners[0] != 3 || owners[1] != 1) return 2;
    word *r = record(context, p, 42, 0);
    if (r != objects[2] || slots[0] != (word)p || slots[8] != 0 ||
        owners[0] != 4 || owners[2] != 1) return 3;
    for (word i = 1; i < 8; ++i) if (slots[i] != 42) return 4;
    stop = 1;
    if (pair(context, p, p) || failures != 1 || site != 1 ||
        owners[0] != 4 || owners[1] != 1) return 5;
    return 0;
}
