// Recursive construction and borrowed traversal from binary_trees.coil.
// The runtime interns Leaf, but each returned Node owns its two children.
typedef unsigned long word;
#ifdef WIDE_TREE
#define bottom_up grow
#ifdef BUILD_WORDS
enum { width = 15, depth = 2 };
#else
enum { width = 16, depth = 2 };
#endif
#else
enum { width = 2, depth = 5 };
#endif
extern word *bottom_up(word *ctx, long depth);
extern long item_check(word *ctx, word *tree);
#ifdef READ_WORDS
static word reader_site;
extern long check_words(word *ctx, word left, word right, word tag) __asm__("item_check$words");
#endif

#ifdef BUILD_WORDS
struct tree_words { word child[width], tag; };
#ifdef WIDE_TREE
extern struct tree_words build_words(word *ctx, long depth) __asm__("grow$words");
enum { split_left = width + 3, split_sub = split_left + width };
#else
extern struct tree_words build_words(word *ctx, long depth) __asm__("bottom_up$words");
enum { split_left = 15, split_sub = split_left + width };
#endif
#endif

enum { capacity = 32 };
static word context, leaf[] = {3, 0, 0};
static word nodes[capacity][5 + width], refs[capacity], used;
static word calls, fail_at, reports, queues, retains, releases;
static word *pending[capacity];
static word live, sites[depth + 1];

static word index_of(word *p) {
    for (word i = 0; i < used; ++i)
        if (p == nodes[i]) return i;
    __builtin_trap();
}

static word *fields(word *p) {
    return width > 4 ? (word *)p[3] : p + 3;
}

static void retain(word *p) {
    if (p != leaf) ++refs[index_of(p)];
}

static void drop(word *p) {
    if (p == leaf) return;
    word i = index_of(p);
    if (!refs[i]) __builtin_trap();
    if (!--refs[i]) {
        for (word j = 0; j < width; ++j) drop((word *)fields(p)[j]);
    }
}

word *coil_native_alloc(word *ctx, word kind, word *words, word count, word extra) {
    if (ctx != &context || context || kind != 2 || live >= capacity) __builtin_trap();
    if (!count) {
        if (words || extra) __builtin_trap();
    } else {
        const word kinds = 0xaaaaaaaaUL >> (2 * (16 - width));
        if (count != width || !words || extra != ((kinds << 32) | 1) || live < width)
            __builtin_trap();
        for (word i = 0; i < width; ++i)
            if (words[i] != (word)pending[live - width + i]) __builtin_trap();
    }
    if (++calls == fail_at) {
        context = 2;
        return 0;
    }
    if (!count) {
        pending[live++] = leaf;
        return leaf;
    }
    if (used >= capacity) __builtin_trap();
    word *p = nodes[used++];
    p[0] = 3;
    p[1] = 1;
    if (width > 4) {
        p[2] = 1;
        p[3] = (word)(p + 5);
        p[4] = width;
    } else {
        p[2] = width << 8;
    }
    for (word i = 0; i < width; ++i) {
        fields(p)[i] = words[i];
        retain((word *)words[i]);
    }
    live -= width;
    pending[live++] = p;
    return p;
}

word coil_native_rc(word *ctx, word *p, word action) {
    if (ctx != &context || context || !p || action > 1) __builtin_trap();
    if (action) {
        if (retains != used || !used || releases >= used * width ||
            (word)p != fields(nodes[used - 1])[releases % width]) __builtin_trap();
        ++releases;
        drop(p);
    } else {
        if (!used || p != nodes[used - 1] || refs[index_of(p)]) __builtin_trap();
        ++retains;
        retain(p);
    }
    return 0;
}

word report_panic(word *ctx, word reason, word site) {
    if (ctx != &context || calls != fail_at || reports > depth) __builtin_trap();
#ifdef READ_WORDS
    if (reader_site) {
        if (reason || reports > 1 || context != 2 * reports ||
            site != (reports ? reader_site : 5)) __builtin_trap();
        context = 2;
        sites[reports++] = site;
        return 0;
    }
#endif
    if (calls) {
        if (context != 2 || reason) __builtin_trap();
    } else {
        if (context || reason != 1) __builtin_trap();
        context = 2;
    }
    sites[reports++] = site;
    return 0;
}

// Failure in child i leaves exactly the previous i children alive.
// Count repeated frozen leaf handles separately, ignoring empty homes.
word queue_cleanup(word *ctx, word *words, word count) {
    if (ctx != &context || context != 2 || ++queues != reports || !words) __builtin_trap();
    word site = sites[reports - 1];
    word slots = width, completed = site <= width ? site : 0;
#ifdef BUILD_WORDS
    // The last child transfers immediately, so it never needs a home.
    if (site >= split_left && site <= split_sub) {
        slots = width - 1;
        completed = site == split_sub ? 0 : site - split_left;
    }
#endif
    if (count != slots) __builtin_trap();
    for (word i = count; i; --i) {
        word *p = (word *)words[i - 1];
        if (!!p != (i <= completed)) __builtin_trap();
        if (!p) continue;
        if (!live || pending[live - 1] != p) __builtin_trap();
        --live;
        drop(p);
    }
    return 0;
}

static word size_at(word height) {
    word size = 1;
    while (height--) size = 1 + width * size;
    return size;
}

// Allocation is postorder. Walk the failure trace backwards from the root.
static int trace(word height, word at, word n) {
    while (n) {
        if (at == size_at(height))
            return n == 1 && sites[0] == (height ? width : width + 1);
        if (!height) return 0;
        word child = size_at(--height);
        if (sites[--n] != (at - 1) / child) return 0;
        at = 1 + (at - 1) % child;
    }
    return 0;
}

static void reset(word failure) {
    context = used = calls = reports = queues = retains = releases = live = 0;
    fail_at = failure;
}

static int balanced(void) {
    if (queues != reports || retains != used || releases != width * used) return 5;
    for (word i = 0; i < used; ++i)
        if (refs[i]) return 6;
    return 0;
}

static int check(word height, word failure) {
    reset(failure);
    word *result = bottom_up(&context, height);
    if (failure) {
        if (result || context != 2 || calls != failure || live ||
            !trace(height, failure, reports)) return 1;
    } else {
        word size = size_at(height);
        if (context || reports || calls != size || used != size / width || live != 1 ||
            result != pending[0]) return 2;
#ifndef WIDE_TREE
        if (item_check(&context, result) != (long)size || context || reports) return 3;
#ifdef READ_WORDS
        // Leaf never exposes its inactive payload. Check both the actual
        // root and synthetic parents borrowing shared or unequal subtrees.
        if (check_words(&context, 1, ~0UL, 0) != 1) return 8;
        if (height && check_words(&context, result[3], result[4], 1) != (long)size) return 9;
        if (check_words(&context, (word)result, (word)result, 1) != (long)(2 * size + 1))
            return 10;
        if (check_words(&context, (word)leaf, (word)result, 1) != (long)size + 2 ||
            check_words(&context, (word)result, (word)leaf, 1) != (long)size + 2) return 11;
        if (context || reports || calls != size || retains != used || releases != 2 * used)
            return 12;
#endif
#endif
        for (word i = 0; i < used; ++i)
            if (refs[i] != 1) return 4;
        drop(result);
    }
    return balanced();
}

#ifdef BUILD_WORDS
static int check_split(word height, word failure) {
    reset(failure);
    struct tree_words result = build_words(&context, height);
    if (failure) {
        // The ABI result is unspecified on panic. Only the live cleanup
        // slots and the trace may be inspected.
        word child = size_at(height - 1);
        if (context != 2 || calls != failure || live || reports < 2 ||
            sites[reports - 1] != split_left + (failure - 1) / child ||
            !trace(height - 1, 1 + (failure - 1) % child, reports - 1)) return 14;
    } else {
        word size = size_at(height);
        if (context || reports || calls != size - 1 || result.tag != (height != 0)) return 15;
        if (live != (height ? width : 0) || used != (height ? size / width - 1 : 0))
            return 16;
        for (word i = 0; i < width; ++i)
            if (result.child[i] != (height ? (word)pending[i] : 0)) return 17;
#ifdef READ_WORDS
        if (check_words(&context, result.child[0], result.child[1], result.tag) != (long)size ||
            context || reports || calls != size - 1) return 18;
#endif
        for (word i = 0; i < used; ++i)
            if (refs[i] != 1) return 19;
        // The caller independently owns the children, even when
        // the runtime interns them as the same frozen leaf.
        while (live) drop(pending[--live]);
    }
    return balanced();
}
#endif

int main(void) {
#ifdef READ_WORDS
    // A null child fails the boxed tag check, then reports its caller.
    // The first failure must skip the inaccessible right child.
    for (reader_site = 11; reader_site <= 12; ++reader_site) {
        reports = context = 0;
        word left = reader_site == 11 ? 0 : (word)leaf;
        word right = reader_site == 11 ? 1 : 0;
        if (check_words(&context, left, right, 1) || reports != 2 ||
            context != 2 || queues || calls || retains || releases) return 13;
    }
    reader_site = reports = context = 0;
#endif
    // MIN - 1 must panic before any owner exists.
    if (bottom_up(&context, -0x7fffffffffffffffL - 1) || context != 2 ||
        queues != 1 || reports != 1 || sites[0] != width + 2 || calls || live) return 7;
#ifdef BUILD_WORDS
    reset(0);
    (void)build_words(&context, -0x7fffffffffffffffL - 1);
    if (context != 2 || queues != 1 || reports != 1 || sites[0] != split_sub ||
        calls || retains || releases || live) return 20;
#endif
    for (word h = 0; h <= depth; ++h) {
        for (word fail = 0; fail <= size_at(h); ++fail) {
            int status = check(h, fail);
            if (status) return status;
#ifdef BUILD_WORDS
            if (fail < size_at(h)) {
                status = check_split(h, fail);
                if (status) return status;
            }
#endif
        }
    }
    return 0;
}
