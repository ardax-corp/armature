// Recursive Expr construction and borrowed evaluation from enum_payload_walk.coil.
typedef unsigned long word;
extern word *build(word *ctx, long depth, long seed);
extern long eval(word *ctx, word *expr, long x, long y);

enum { num, var, bin, cond, capacity = 128 };
struct expr {
    word tag, children, child[3], parent, position;
    long scalar;
};
static struct expr plan[capacity];
static word nodes[capacity][6], refs[capacity];
static word size, context, calls, fail_at, retains, released, reports, queues;
static word frame, completed, arithmetic_site;

// Number the expected allocations in postorder. The order of children
// also determines which earlier siblings are live at each possible fault.
static word prepare(long depth, long seed) {
    long s = seed * 48271 % 2147483647;
    word tag = depth ? (s % 7 ? bin : cond) : (seed % 3 ? num : var);
    word n = depth ? tag : 0;
    word children[3];
    for (word i = 0; i < n; ++i) children[i] = prepare(depth - 1, s + (long)i + 1);
    if (++size >= capacity) __builtin_trap();
    struct expr *e = &plan[size];
    e->tag = tag;
    e->scalar = depth ? s % 3 : seed % (tag == num ? 10 : 2);
    e->parent = 0;
    e->children = n;
    for (word i = 0; i < n; ++i) {
        word child = children[i];
        e->child[i] = child;
        plan[child].parent = size;
        plan[child].position = i;
    }
    return size;
}

static long expected(word id, long x, long y) {
    struct expr *e = &plan[id];
    if (e->tag == num) return e->scalar;
    if (e->tag == var) return e->scalar ? y : x;
    long a = expected(e->child[0], x, y);
    if (e->tag == cond) return expected(e->child[a % 2 ? 2 : 1], x, y);
    long b = expected(e->child[1], x, y);
    return (e->scalar == 0 ? a + b : e->scalar == 1 ? a - b : a * b) % 1000003;
}

static void drop(word id) {
    if (!refs[id]) __builtin_trap();
    if (!--refs[id])
        for (word i = 0; i < plan[id].children; ++i) drop(plan[id].child[i]);
}

word *coil_native_alloc(word *ctx, word kind, word *words, word count, word extra) {
    if (ctx != &context || context || kind != 2 || !words || calls >= size ||
        retains != calls || released != plan[calls].children) __builtin_trap();
    struct expr *e = &plan[++calls];
    word kinds = e->tag == bin ? 41 : e->tag == cond ? 42 : 1;
    word offset = e->tag != cond;
    if (count != offset + e->children || extra != ((kinds << 32) | e->tag) ||
        (offset && words[0] != (word)e->scalar)) __builtin_trap();
    for (word i = 0; i < e->children; ++i) {
        word child = e->child[i];
        if (words[offset + i] != (word)nodes[child] || refs[child] != 1) __builtin_trap();
    }
    if (calls == fail_at) {
        context = 2;
        frame = calls;
        completed = e->children;
        return 0;
    }
    word *p = nodes[calls];
    p[0] = 3;
    p[1] = e->tag;
    p[2] = count << 8;
    for (word i = 0; i < count; ++i) p[3 + i] = words[i];
    for (word i = 0; i < e->children; ++i) ++refs[e->child[i]];
    released = 0;
    return p;
}

word coil_native_rc(word *ctx, word *p, word action) {
    if (ctx != &context || context || !calls || action > 1) __builtin_trap();
    if (!action) {
        if (p != nodes[calls] || refs[calls] || ++retains != calls) __builtin_trap();
        ++refs[calls];
    } else {
        if (retains != calls || released >= plan[calls].children) __builtin_trap();
        word child = plan[calls].child[released++];
        if (p != nodes[child] || refs[child] != 2) __builtin_trap();
        drop(child);
    }
    return 0;
}

word report_panic(word *ctx, word reason, word site) {
    if (ctx != &context || (!arithmetic_site && calls != fail_at) || reports != queues) __builtin_trap();
    if (arithmetic_site) {
        if (context || reason != 1 || site != arithmetic_site) __builtin_trap();
        context = 2;
    } else {
        // In each recursive arm the allocation site follows its calls.
        word tag = plan[frame].tag;
        word expected_site = tag == bin ? completed : tag == cond ? 5 + completed :
                             tag == var ? 3 : 4;
        if (!frame || context != 2 || reason || site != expected_site) __builtin_trap();
    }
    ++reports;
    return 0;
}

// A Bin skips its scalar opcode. Its first child uses cleanup slot zero
// even though Coil stores that owner in MIR home two.
word queue_cleanup(word *ctx, word *words, word count) {
    if (ctx != &context || context != 2 || !words || count != 3 ||
        ++queues != reports) __builtin_trap();
    for (word i = 0; i < count; ++i) {
        if (i < completed) {
            word child = plan[frame].child[i];
            if (words[i] != (word)nodes[child] || refs[child] != 1) __builtin_trap();
            drop(child);
        } else if (words[i]) __builtin_trap();
    }
    completed = plan[frame].position;
    frame = plan[frame].parent;
    return 0;
}

static void reset(word failure) {
    context = calls = retains = released = reports = queues = frame = completed = 0;
    arithmetic_site = 0;
    fail_at = failure;
}

static int check(long depth, long seed) {
    size = 0;
    word root = prepare(depth, seed);
    for (word failure = 0; failure <= size; ++failure) {
        reset(failure);
        word *result = build(&context, depth, seed);
        if (failure) {
            if (result || context != 2 || calls != failure || !reports ||
                queues != reports || frame || retains != failure - 1) return 1;
        } else {
            if (context || reports || queues || result != nodes[root] ||
                calls != size || retains != size || released != plan[root].children) return 2;
            for (long x = -3; x <= 3; ++x)
                if (eval(&context, result, x, x + 5) != expected(root, x, x + 5) ||
                    context || reports || queues) return 3;
            for (word i = 1; i <= size; ++i)
                if (refs[i] != 1) return 4;
            drop(root);
        }
        for (word i = 1; i <= size; ++i)
            if (refs[i]) return 5;
    }
    return 0;
}

int main(void) {
#ifdef FAIL_ARGUMENT
    // The test archive replaces the second Bin or second/third If
    // increment with MAX. Earlier children are already owned by build.
    _Static_assert(FAIL_ARGUMENT >= 1 && FAIL_ARGUMENT <= 3, "invalid argument");
    reset(0);
    long seed = FAIL_ARGUMENT == 1 ? 1 : 7;
    frame = prepare(1, seed);
    word live = FAIL_ARGUMENT == 3 ? 2 : 1;
    completed = live;
    arithmetic_site = FAIL_ARGUMENT == 1 ? 12 : FAIL_ARGUMENT == 2 ? 15 : 16;
    if (build(&context, 1, seed) || context != 2 || calls != live ||
        reports != 1 || queues != 1 || frame || retains != calls) return 7;
    for (word i = 1; i <= calls; ++i)
        if (refs[i]) return 8;
    // The unmodified leaf arm must still be callable after cleanup.
    return check(0, 7);
#else
    // Overflow before the first child, in the seed product or either
    // branch's depth decrement. No cleanup slot may hold a value.
    const long max = 0x7fffffffffffffffL;
    for (int i = 0; i < 3; ++i) {
        reset(0);
        arithmetic_site = i == 0 ? 9 : i == 1 ? 10 : 13;
        if (build(&context, i ? -max - 1 : 1, i ? (i == 1 ? 1 : 7) : max) ||
            context != 2 || calls || reports != 1 || queues != 1) return 6;
    }
    for (long depth = 0; depth <= 4; ++depth)
        for (long seed = 1; seed <= 7; ++seed) {
            int status = check(depth, seed);
            if (status) return status;
        }
    return 0;
#endif
}
