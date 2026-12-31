// Repeat the benchmark with Armature's boxed tree functions, bypassing
// the toolkit's specialized calls in the original main implementation.
#include <stdio.h>
#include <stdlib.h>

typedef unsigned long word;
extern word *bottom_up(word *ctx, long depth);
extern long item_check(word *ctx, word *tree);
extern word coil_native_rc(word *ctx, word *tree, word action);

word report_panic(word *ctx, word reason, word site) {
    (void)ctx;
    fprintf(stderr, "binary trees panic %lu at site %lu\n", reason, site);
    abort();
}

word queue_cleanup(word *ctx, word *words, word count) {
    (void)ctx;
    (void)words;
    (void)count;
    abort();
}

static word *build(word *ctx, long depth) {
    word *tree = bottom_up(ctx, depth);
    if (!tree || *ctx) abort();
    return tree;
}

static long check_and_drop(word *ctx, word *tree, long depth) {
    long count = item_check(ctx, tree);
    if (*ctx || count != (2L << depth) - 1) abort();
    coil_native_rc(ctx, tree, 1);
    if (*ctx) abort();
    return count;
}

long binary_driver(word *ctx) {
    enum { n = 10 };
    long sum = check_and_drop(ctx, build(ctx, n + 1), n + 1);
    word *long_lived = build(ctx, n);
    for (long depth = 4; depth <= n; depth += 2) {
        long iterations = 1L << (n - depth + 4);
        for (long i = 0; i < iterations; ++i)
            sum += check_and_drop(ctx, build(ctx, depth), depth);
    }
    sum += check_and_drop(ctx, long_lived, n);
    // The marker distinguishes this entry from the original benchmark.
    printf("Armature binary trees %ld\n", sum);
    return 0;
}
