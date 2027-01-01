// The caller releases the option tag exactly once, including for None.
typedef unsigned long word;
static word ctx[5], drops, tag;

#ifdef LANES
extern word choice_or(word *, word *, word);
static word lane[2], keeps, reads, frames, fail;

word coil_native_len(word *values) {
    if (values != lane || *ctx) __builtin_trap();
    return 1;
}

word coil_native_lane_index(word *context, word *values, word index) {
    if (context != ctx || *ctx || values != lane || index || reads++) __builtin_trap();
    ctx[4] = lane[1];
    if (fail) *ctx = 2;
    return lane[0];
}

#if TRAPPING
#include "fixture_exit.h"

word provider_trap(word reason, word site) {
    finish(site || reason != (fail ? 0UL : 5UL) || *ctx != (fail ? 2UL : 0UL) ||
           keeps || drops || reads != fail);
}
#else
word provider_bail(word *context, word reason, word site) {
    if (context != ctx || site || frames || reason != (fail ? 0UL : 5UL) ||
        *ctx != (fail ? 2UL : 0UL)) __builtin_trap();
    *ctx = 2;
    frames++;
    return 0;
}

word product_bail(word *context, word reason, word site) {
    if (context != ctx || site || frames != 1 || reason || *ctx != 2) __builtin_trap();
    frames++;
    return 0;
}
#endif
#else
extern word chosen(word *, word, _Bool, word);
extern double read_or(word *, double, _Bool, double);
extern _Bool flag_or(word *, _Bool, _Bool, _Bool);

word product_bail(word *context, word reason, word site) {
    (void)context;
    (void)reason;
    (void)site;
    __builtin_trap();
}
#endif

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx) __builtin_trap();
    // Force the caller to use the saved tag, even after a helper call.
    ctx[4] = 123;
#ifdef LANES
    if (!action) {
        if (reads != 1 || keeps >= 2 || value != lane[keeps++]) __builtin_trap();
        return 0;
    }
    if (keeps != 2) __builtin_trap();
#endif
    if (action != 1 || value != tag || drops++) __builtin_trap();
    return 0;
}

int main(void) {
    for (tag = 0; tag < 2; tag++) {
        drops = 0;
#ifdef LANES
        lane[0] = tag ? 173 : 0;
        lane[1] = tag;
        keeps = reads = 0;
        if (choice_or(ctx, lane, 0) != (tag ? 173UL : (word)-17) ||
            keeps != 2 || drops != 1 || frames || *ctx) return 1;
#else
        word wide = 0x8000000000000001UL;
        if (chosen(ctx, wide, tag, 42) != (tag ? wide : 42) || drops != 1) return 2;
        drops = 0;
        union { double x; word bits; } value = {read_or(ctx, -0.0, tag, -1.25)};
        if ((tag ? value.bits != 1UL << 63 : value.x != -1.25) || drops != 1) return 3;
        for (word flag = 0; flag < 2; flag++) {
            drops = 0;
            if (flag_or(ctx, flag, tag, !flag) != (tag ? flag : !flag) || drops != 1) return 4;
        }
#endif
    }
#ifdef LANES
    // Neither a bounds error nor a failed helper may retain a placeholder
    // result or release its second word. Each trap terminates the process.
#if TRAPPING
    fail = TRAPPING - 1;
    keeps = reads = drops = 0;
    (void)choice_or(ctx, lane, fail ? 0 : ~0UL);
    return 6;
#else
    for (fail = 0; fail < 2; fail++) {
        *ctx = keeps = reads = drops = frames = 0;
        if (choice_or(ctx, lane, fail ? 0 : ~0UL) || frames != 2 ||
            *ctx != 2 || keeps || drops || reads != fail) return 5;
    }
#endif
#endif
    return 0;
}
