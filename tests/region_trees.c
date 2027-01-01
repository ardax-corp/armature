// The caller owns the entire region. Reference-count hooks observe
// transfers but must never recycle individual slots within an epoch.
#include "../adapters/region.h"
typedef uintptr_t word;
struct tree { word left, right, tag; };
extern word *boxed(word *, long) __asm__("bottom_up$region");
extern struct tree split(word *, long) __asm__("bottom_up$region$words");
extern long item_check(word *, word *);
extern long check_words(word *, word, word, word) __asm__("item_check$words");

enum { depth = 5, capacity = (2 << depth) - 1, split_left = 15, split_sub = 17 };
static const word immortal_enum = (0xffffffffUL << 32) | 3;
static struct arm_region region;
static word arena[capacity][9], pending[depth + 1], context;
static word used, live, fail_at, reports, queues, site, next_rc;
static word path[depth + 1], frames;

word *coil_native_region_alloc(word *ctx, word kind, word *args, word n, word extra) {
    if (ctx != &context || context || kind != 2 || used >= capacity || next_rc)
        __builtin_trap();
    if (n) {
        if (n != 2 || extra != ((10UL << 32) | 1) || !args || live < 2 ||
            args[0] != pending[live - 2] || args[1] != pending[live - 1]) __builtin_trap();
    } else if (args || extra) __builtin_trap();
    word before = region.next;
    word *p = arm_region_enum(&region, kind, args, n, extra);
    if (!p) {
        if (used + 1 != fail_at || before != region.end || region.next != before)
            __builtin_trap();
        context = 2;
        return 0;
    }
    if (used + 1 == fail_at || p != arena[used] || region.next != before + sizeof arena[0] ||
        p[0] != immortal_enum || p[1] != (unsigned)extra) __builtin_trap();
    ++used;
    if (n) {
        if (p[3] != args[0] || p[4] != args[1]) __builtin_trap();
        live -= n;
        next_rc = 1;
    }
    if (live > depth) __builtin_trap();
    pending[live++] = (word)p;
    return p;
}

word coil_native_rc(word *ctx, word *p, word action) {
    if (ctx != &context || context || !next_rc || p[0] != immortal_enum) __builtin_trap();
    // A node is retained once, then its two incoming owners are released.
    word *node = arena[used - 1];
    if (next_rc == 1 ? action || p != node : action != 1 || (word)p != node[next_rc + 1])
        __builtin_trap();
    next_rc = (next_rc + 1) & 3;
    return 0;
}

word report_panic(word *ctx, word reason, word location) {
    if (ctx != &context || reports != queues || !frames || location != path[--frames])
        __builtin_trap();
    if (fail_at) {
        if (context != 2 || reason || used + 1 != fail_at) __builtin_trap();
    } else {
        if (context || reason != 1 || used) __builtin_trap();
        context = 2;
    }
    ++reports;
    site = location;
    return 0;
}

word queue_cleanup(word *ctx, word *words, word count) {
    word slots = site >= split_left ? 1 : 2;
    word owners = site >= split_left ? site == split_left + 1 : site <= 2 ? site : 0;
    if (ctx != &context || context != 2 || ++queues != reports || !words ||
        count != slots || live < owners) __builtin_trap();
    live -= owners;
    for (word i = 0; i < slots; ++i)
        if (words[i] != (i < owners ? pending[live + i] : 0)) __builtin_trap();
    return 0;
}

// Allocation is postorder. Record the path from the root to the failed
// allocation. A split root has two calls and no allocation of its own.
static void failure_path(word h, word at, word unpacked) {
    while (at != (2UL << h) - 1) {
        word child = (1UL << h) - 1;
        word right = at > child;
        path[frames++] = (unpacked ? split_left : 0) + right;
        if (right) at -= child;
        unpacked = 0;
        --h;
    }
    path[frames++] = h ? 2 : 3;
}

static int check(word unpacked, long h, word failure) {
    // Rewind the same bump storage after success and after partial trees.
    for (word i = 0; i < used; ++i) {
        if (arena[i][0] != immortal_enum) return 1;
        arena[i][0] = 0;
    }
    used = live = reports = queues = context = frames = next_rc = 0;
    // Expose exactly the slots before the failing allocation. The
    // generated allocator must report exhaustion without moving next.
    region.next = (word)arena;
    region.end = region.next + (failure ? (failure - 1) * sizeof arena[0] : sizeof arena);
    fail_at = failure;
    if (failure) failure_path(h, failure, unpacked);
    if (h < 0) path[frames++] = unpacked ? split_sub : 4;
    long result = 0;
    if (unpacked) {
        struct tree t = split(&context, h);
        if (!context) {
            if (t.tag != (word)(h != 0) || live != (h ? 2UL : 0UL) ||
                t.left != (h ? pending[0] : 0) || t.right != (h ? pending[1] : 0)) return 2;
            result = check_words(&context, t.left, t.right, t.tag);
        }
    } else {
        word *p = boxed(&context, h);
        if (!context) {
            if (live != 1 || pending[0] != (word)p) return 3;
            result = item_check(&context, p);
        }
    }
    if (next_rc || reports != queues || frames) return 4;
    if (failure || h < 0) return context != 2 || live || !reports ? 5 : 0;
    word size = (2UL << h) - 1;
    if (context || reports || used != size - unpacked || result != (long)size) return 6;
    return 0;
}

int main(void) {
    for (word mode = 0; mode <= 1; ++mode) {
        int status = check(mode, -0x7fffffffffffffffL - 1, 0);
        if (status) return status;
        for (long h = 0; h <= depth; ++h)
            for (word fail = 0; fail < (2UL << h) - mode; ++fail) {
                status = check(mode, h, fail);
                if (status) return status;
            }
    }
    return 0;
}
