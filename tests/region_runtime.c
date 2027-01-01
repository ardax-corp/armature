// Test host for binary_trees.coil on Linux x86-64. The driver consumes
// each region tree before the next build. Its long-lived tree uses the
// ordinary heap. No pointer from an earlier build may survive a reset.
#include "../adapters/region.h"
#include <stdlib.h>

typedef uintptr_t word;

// The depth-11 split tree needs 2046 boxed internal nodes and one
// shared Leaf. Even the Leaf belongs only to the current build.
static word storage[2048][9];
static struct arm_region region;
static word *leaf;
static word seen, builds;

void begin_tree_region(void) {
    ++builds;
    region = arm_region_init(storage, sizeof storage);
    leaf = NULL;
}

word *coil_native_region_alloc(void *ctx, word kind, word *args, word n, word extra) {
    if (!ctx || !builds || kind != 2) abort();
    if (!n) {
        if (extra || args) abort();
        if (leaf) return leaf;
    } else if (n != 2 || !args || extra != ((UINT64_C(10) << 32) | 1)) {
        abort();
    }
    word *node = arm_region_enum(&region, kind, args, n, extra);
    if (!node) abort();
    if (!n) leaf = node;
    seen |= n ? 2 : 1;
    return node;
}

__attribute__((destructor)) static void check_regions(void) {
    if (seen != 3 || builds < 2) abort();
}
