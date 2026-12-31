// The first non-floating width reaches the nested mixed64 call. Fail
// each allocation and comparison in turn, including inside the callee.
typedef unsigned long word;
enum { WIDTH_COUNT = 25 };
#if defined(__clang__)
extern _Bool scan(word *, word *) __asm__("armature::ir::has_float");
#else
extern _Bool scan(word *, word *) __asm__("\"armature::ir::has_float\"");
#endif

static word ctx[1], variants[WIDTH_COUNT], input[3], size, reads, calls, stop, reports, queued;
static word *owner;
static word lengths, shrink;

static void step(word *context) {
    if (context != ctx || *ctx || !owner) __builtin_trap();
    if (++calls == stop) *ctx = 2;
}

word coil_native_len(word *array) {
    if (*ctx || array != input || owner) __builtin_trap();
    return ++lengths == shrink ? 0 : size;
}

word *coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != input || owner || index != reads || index >= size)
        __builtin_trap();
    return &input[reads++];
}

word coil_native_rc(word *context, word *value, word action) {
    if (context != ctx || *ctx || !reads || value != &input[reads-1]) __builtin_trap();
    if (!action && !owner) owner = value;
    else if (action == 1 && owner == value) owner = 0;
    else __builtin_trap();
    return 0;
}

word *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    if (kind != 2 || data || count || extra >= WIDTH_COUNT) __builtin_trap();
    step(context);
    return &variants[extra];
}

word coil_native_eq(word *context, word *a, word *b) {
    if (a != owner || !b || *b >= WIDTH_COUNT || b != &variants[*b]) __builtin_trap();
    step(context);
    return *a == *b;
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || reason != (shrink ? 5UL : 0UL) || queued || (!shrink && !*ctx)) __builtin_trap();
    *ctx = 2;
    ++reports;
    return 0;
}

word queue_cleanup(word *context, word **words, word count) {
    if (context != ctx || !*ctx || !reports || count != 1 || (!shrink && !owner) || words[0] != owner)
        __builtin_trap();
    ++queued;
    owner = 0;
    return 0;
}

int main(void) {
    if (scan(ctx, input) || reads || owner) return 1;
    size = 3;
    for (word i = 0; i < WIDTH_COUNT; ++i) variants[i] = i;
    for (word i = 0; i < WIDTH_COUNT; ++i) {
        reads = calls = 0;
        input[1] = i;
        int found = i >= 4 && i <= 12;
        if (scan(ctx, input) != found || reads != (found ? 2UL : 3UL) || owner) return 2;
    }
    word total = calls;
    for (stop = 1; stop <= total; ++stop) {
        *ctx = reads = calls = reports = queued = 0;
        if (scan(ctx, input) || owner || calls != stop || !reports || queued != 1) return 3;
    }
    // Make the second bounds check observe a shorter array. The
    // preceding iteration has already released its owner.
    *ctx = reads = calls = reports = queued = lengths = stop = 0;
    shrink = 3;
    if (scan(ctx, input) || reads != 1 || owner || reports != 1 || queued != 1) return 4;
    return 0;
}
