// Test host for binary_trees.coil on Linux x86-64. The driver consumes
// each region tree before the next build. Its long-lived tree uses the
// ordinary heap. No pointer from an earlier build may survive a reset.
#include <stdint.h>
#include <stdlib.h>

typedef uintptr_t word;
#define IMMORTAL_ENUM ((UINT64_C(0xffffffff) << 32) | 3)
static word leaf[9] = {IMMORTAL_ENUM};
static word nodes[2048][9];
static word used, seen, builds;

void begin_tree_region(void) {
    ++builds;
    used = 0;
}

// Both children are immortal, so resetting requires no deferred drops.
// The layout is Coil's inline enum with tag 1 and two reference words.
word *coil_native_region_alloc(void *ctx, word kind, word *args, word n, word extra) {
    if (!ctx || !builds || kind != 2) abort();
    if (!n) {
        if (extra || args) abort();
        seen |= 1;
        return leaf;
    }
    if (n != 2 || !args || extra != ((UINT64_C(10) << 32) | 1) ||
        used == sizeof nodes / sizeof nodes[0]) abort();
    word *node = nodes[used++];
    node[0] = IMMORTAL_ENUM;
    node[1] = 1;
    node[2] = (UINT64_C(10) << 32) | (2 << 8);
    node[3] = args[0];
    node[4] = args[1];
    seen |= 2;
    return node;
}

__attribute__((destructor)) static void check_regions(void) {
    if (seen != 3 || builds < 2) abort();
}
