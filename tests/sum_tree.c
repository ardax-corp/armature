// Recursive borrowed match from Coil's examples/tree.coil.
typedef unsigned long word;
extern long sum_tree(long *ctx, word *tree);

enum { tag, payload, left_call, right_call, left_add, right_add };
static long context, frames, cause, sites[3];

long report_panic(long *ctx, long reason, long site) {
    if (ctx != &context || frames >= 3) __builtin_trap();
    if (!frames) {
        if (*ctx) __builtin_trap();
        cause = reason;
        *ctx = 2;
    } else if (*ctx != 2 || reason) __builtin_trap();
    sites[frames++] = site;
    return 0;
}

// Every child remains borrowed from its parent, including shared subtrees.
long coil_native_rc(long *ctx, word *tree, long action) {
    (void)ctx;
    (void)tree;
    (void)action;
    __builtin_trap();
}

static int failed(word *tree, long reason, long inner, long caller, long outer) {
    context = frames = 0;
    if (sum_tree(&context, tree) || context != 2 || cause != reason ||
        frames != 1 + (caller >= 0) + (outer >= 0) || sites[0] != inner) return 0;
    return (caller < 0 || sites[1] == caller) && (outer < 0 || sites[2] == outer);
}

int main(void) {
    // Leaf carries no payload. Its inaccessible spill pointer must never
    // be followed. Include both inline and spilled Node storage.
    static word leaf[] = {3, 0, 1, 1, 0};
    static word left[] = {3, 1, 3 << 8, 2, (word)leaf, (word)leaf};
    static word slots[] = {3, (word)leaf, (word)leaf};
    static word right[] = {3, 1, 1, (word)slots, 3};
    static word root[] = {3, 1, 3 << 8, 1, (word)left, (word)right};
    if (sum_tree(&context, leaf) || sum_tree(&context, root) != 6 || frames) return 1;
    root[5] = (word)left;
    if (sum_tree(&context, root) != 5 || frames) return 2;
    root[5] = (word)right;

    // A malformed grandchild stops at the nested tag check. The
    // ancestor must propagate the panic before touching its right arm.
    static word wrong[] = {2, 0};
    left[5] = (word)wrong;
    root[5] = 1;
    if (!failed(root, 0, tag, right_call, left_call)) return 3;
    left[5] = (word)leaf;
    root[5] = (word)right;
    right[4] = 2;
    if (!failed(root, 0, payload, right_call, -1)) return 4;
    right[4] = 3;
    slots[1] = 0;
    if (!failed(root, 0, tag, left_call, right_call)) return 5;
    slots[1] = (word)leaf;

    // The first addition precedes the second recursive call.
    const word max = 0x7fffffffffffffffUL;
    root[3] = max;
    root[5] = 1;
    if (!failed(root, 1, left_add, -1, -1)) return 6;
    root[3] = max - 2;
    root[5] = (word)right;
    if (!failed(root, 1, right_add, -1, -1)) return 7;
    root[3] = 1;
    slots[0] = max;
    slots[2] = (word)left;
    if (!failed(root, 1, right_add, right_call, -1)) return 8;
    slots[0] = 3;
    slots[2] = (word)leaf;
    context = frames = 0;
    if (sum_tree(&context, root) != 6 || context || frames) return 9;
    return 0;
}
