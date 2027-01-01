// pick and its three borrowed callees have independent panic site tables.
// With only element in the provider, its bounds check follows one field read.
#ifdef ELEMENT_ONLY
enum { bounds_site = 1 };
#else
enum { bounds_site = 4 };
#endif
typedef unsigned long word;
extern double pick(word *, const word *, word);
static word context[1], frames, reads;

word coil_native_len(word array) {
    if (array != 123) __builtin_trap();
    return 2;
}

word coil_native_index(word *ctx, word array, word index) {
    if (ctx != context || array != 123 || index != 1) __builtin_trap();
    reads++;
    return (word)-17;
}

word provider_bail(word *ctx, word reason, word site) {
    if (ctx != context || *ctx || frames || reason != 5 || site != bounds_site) __builtin_trap();
    *ctx = 2;
    frames++;
    return 0;
}

word product_bail(word *ctx, word reason, word site) {
    if (ctx != context || *ctx != 2 || frames != 1 || reason || site != 1) __builtin_trap();
    frames++;
    return 0;
}

int main(void) {
    word point[] = {2, 0, 2 << 8, 77, 0x3fc0000000000000UL};
    word slots[] = {(word)point, 123, 0, 0, 0, 0, 0, 0, 1};
    word series[] = {2, 0, 1, (word)slots, 9};
    // The enabled branch must skip the out-of-bounds index.
    if (pick(context, series, 2) != 0.125 || reads || frames) return 1;
    slots[8] = 0;
    if (pick(context, series, 1) != -17.0 || reads != 1 || frames) return 2;
    if (pick(context, series, 2) != 0.0 || reads != 1 || frames != 2 || *context != 2) return 3;
    return 0;
}
