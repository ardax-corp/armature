// Feed the real simplifier both a parameter fact and a local constant.
// Numeric option words may be conservatively retained, including zero.
typedef unsigned long word;
typedef struct { word value, present; } Option;
#if defined(__clang__)
extern Option literal(word *, word *, word *, word) __asm__("armature::simplify::literal");
#else
extern Option literal(word *, word *, word *, word) __asm__("\"armature::simplify::literal\"");
#endif

static word ctx[5], params, nodes, facts, width, i32, holds[2], releases;
static word block[] = {2, 0, 2 << 8, (word)&params, (word)&nodes};
static word node[] = {3, 0, 2 << 8, (word)&width, 0};
static word reads, retains, fail, reports, queued, cause;

word coil_native_len(word *array) {
    if (*ctx || (array != &facts && array != &params && array != &nodes)) __builtin_trap();
    return *array;
}

word *coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != &nodes || index || holds[0] || holds[1])
        __builtin_trap();
    return node;
}

word coil_native_lane_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != &facts || index >= facts) __builtin_trap();
    ++reads;
    if (fail) *ctx = 2;
    ctx[4] = index == 0;
    return index ? 0 : 123;
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx) __builtin_trap();
    if (reads) {
        if (action || retains >= 2) __builtin_trap();
        holds[retains++] = value;
        ctx[4] = 77; // Must have captured both words already.
        return 0;
    }
    word slot = value == (word)node;
    if (!slot && value != (word)&width) __builtin_trap();
    if (!action && !holds[slot]) holds[slot] = value;
    else if (action == 1 && holds[slot] == value) {
        holds[slot] = 0;
        ++releases;
    } else __builtin_trap();
    return 0;
}

word *coil_native_alloc(word *context, word kind, word data, word n, word tag) {
    if (context != ctx || *ctx || kind != 2 || data || n || tag) __builtin_trap();
    return &i32;
}

word coil_native_eq(word *context, word *a, word *b) {
    if (context != ctx || *ctx || a != &width || b != &i32 || holds[0] != (word)a || holds[1])
        __builtin_trap();
    return *a == *b;
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || reports++ || queued) __builtin_trap();
    cause = reason;
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *context, word *words, word n) {
    if (context != ctx || !*ctx || !reports || queued++ || n != 2 || words[0] || words[1])
        __builtin_trap();
    return 0;
}

static int check(word id, word value, word present, word lanes, word panic_reason) {
    *ctx = reports = queued = reads = retains = releases = holds[0] = holds[1] = 0;
    cause = ~0UL;
    Option result = literal(ctx, block, &facts, id);
    if (result.value != value || result.present != present || reads != lanes ||
        reports != (panic_reason != ~0UL) || cause != panic_reason || queued != reports) return 1;
    if (lanes && !reports) return retains != 2 || holds[0] != value || holds[1] != present;
    return retains || holds[0] || holds[1];
}

int main(void) {
    params = 3;
    facts = 2;
    nodes = 1;
    if (check(0, 123, 1, 1, ~0UL) || check(1, 0, 0, 1, ~0UL)) return 1;
    if (check(2, 0, 0, 0, ~0UL)) return 2;
    if (check(~0UL, 0, 0, 0, 5) || check(4, 0, 0, 0, 5)) return 3;
    fail = 1;
    if (check(0, 0, 0, 1, 0)) return 4;
    fail = 0;
    node[4] = 0xabcdef0180000001UL;
    if (check(3, 0xffffffff80000001UL, 1, 0, ~0UL) || releases != 2) return 5;
    width = 1;
    if (check(3, node[4], 1, 0, ~0UL) || releases != 2) return 6;
    node[1] = 1;
    if (check(3, 0, 0, 0, ~0UL) || releases != 1) return 7;
    return 0;
}
