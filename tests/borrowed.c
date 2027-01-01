// The caller and provider objects have independent panic site tables.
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

#ifdef TRAPPING
extern word active_or(word *, const word *, word);
// Exit from the handler before the trap instruction. Cross-tests have no libc.
#if defined(__x86_64__)
#include <stdlib.h>
#define finish _Exit
#else
extern _Noreturn void finish(int);
#if defined(__aarch64__)
__asm__(".text\n.globl finish\nfinish:\nmov x8,#93\nsvc #0\n");
#elif defined(__riscv)
__asm__(".text\n.globl finish\nfinish:\nli a7,93\necall\n");
#endif
#endif

word provider_trap(word reason, word site) {
    finish(TRAPPING != 1 || reason != 5 || site != bounds_site || *context || reads != 1);
}

word caller_trap(word reason, word site) {
    finish(TRAPPING != 2 || reason || site != 3 || *context != 2 || reads != 1);
}
#else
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

#endif

int main(void) {
    word point[] = {2, 0, 2 << 8, 77, 0x3fc0000000000000UL};
    word slots[] = {(word)point, 123, 0, 0, 0, 0, 0, 0, 1};
    word series[] = {2, 0, 1, (word)slots, 9};
    // The enabled branch must skip the out-of-bounds index.
    if (pick(context, series, 2) != 0.125 || reads || frames) return 1;
    slots[8] = 0;
    if (pick(context, series, 1) != -17.0 || reads != 1 || frames) return 2;
#ifdef TRAPPING
    slots[2] = 37;
    if (active_or(context, series, 91) != 91) return 4;
    slots[8] = 1;
    if (active_or(context, series, 91) != 37) return 5;
    if (TRAPPING == 1) {
        // The provider catches the out-of-bounds access before a second read.
        slots[8] = 0;
        (void)pick(context, series, 2);
    } else {
        // The caller checks the pending panic before unpacking the pair.
        *context = 2;
        (void)active_or(context, series, 91);
    }
    return 6;
#else
    if (pick(context, series, 2) != 0.0 || reads != 1 || frames != 2 || *context != 2) return 3;
    return 0;
#endif
}
