// Recursive construction and borrowed traversal from binary_trees.coil.
// The runtime interns Leaf, but each returned Node owns its two children.
typedef unsigned long word;
#ifdef WIDE_TREE
#define bottom_up grow
enum { width = 16, depth = 2 };
#else
enum { width = 2, depth = 5 };
#endif
extern word *bottom_up(word *ctx, long depth);
extern long item_check(word *ctx, word *tree);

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
        const word kinds = width == 2 ? 10UL : 0xaaaaaaaaUL;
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
    if (ctx != &context || context != 2 || ++queues != reports || !words || count != width)
        __builtin_trap();
    word site = sites[reports - 1];
    word completed = site <= width ? site : 0;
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
static int trace(word height, word at) {
    word n = reports;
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

static int check(word height, word failure) {
    context = used = calls = reports = queues = retains = releases = live = 0;
    fail_at = failure;
    word *result = bottom_up(&context, height);
    if (failure) {
        if (result || context != 2 || calls != failure || live ||
            !trace(height, failure)) return 1;
    } else {
        word size = size_at(height);
        if (context || reports || calls != size || used != size / width || live != 1 ||
            result != pending[0]) return 2;
#ifndef WIDE_TREE
        if (item_check(&context, result) != (long)size || context || reports) return 3;
#endif
        for (word i = 0; i < used; ++i)
            if (refs[i] != 1) return 4;
        drop(result);
    }
    if (queues != reports || retains != used || releases != width * used) return 5;
    for (word i = 0; i < used; ++i)
        if (refs[i]) return 6;
    return 0;
}

int main(void) {
    // MIN - 1 must panic before any owner exists.
    if (bottom_up(&context, -0x7fffffffffffffffL - 1) || context != 2 ||
        queues != 1 || reports != 1 || sites[0] != width + 2 || calls || live) return 7;
    for (word h = 0; h <= depth; ++h) {
        for (word fail = 0; fail <= size_at(h); ++fail) {
            int status = check(h, fail);
            if (status) return status;
        }
    }
    return 0;
}
