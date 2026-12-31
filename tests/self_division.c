// Exercise the real wide division prepass, including the handoff from
// a retained Apply node to the separately retained Binary payload.
typedef unsigned long word;
#if defined(__clang__)
extern _Bool needs_loop(word *, word *, word *) __asm__("armature::wide_div::needs_loop");
#else
extern _Bool needs_loop(word *, word *, word *) __asm__("\"armature::wide_div::needs_loop\"");
#endif

// Binary now uses direct tag matches. Give it a real payload-free enum
// layout. Width equality still goes through the checked runtime helpers.
static word ctx[1], nodes[2], types[1], op[] = {3, 0, 0}, width, i128 = 2;
static word other[] = {3, 0, 0}, apply[] = {3, 6, 3 << 8, 0, 0, 0};
enum { WIDTH, NODE, OP, HOMES };
static word held[HOMES], calls, stop, reports, queued, reason, reads, acquired;
static word expected_slot;

word coil_native_len(word *array) {
    if (*ctx || (array != nodes && array != types)) __builtin_trap();
    return array == nodes ? 2 : 1;
}

word coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || held[WIDTH] || held[NODE] || held[OP]) __builtin_trap();
    if (array == nodes && index == reads && reads < 2) ++reads;
    else if (array != types || index || reads != 2) __builtin_trap();
    return array[index];
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx || !value) __builtin_trap();
    word slot = value == (word)op ? OP : value == (word)&width ? WIDTH : NODE;
    if (!action && !held[slot]) {
        if (slot == OP && held[NODE] != (word)apply) __builtin_trap();
        held[slot] = value;
        ++acquired;
    } else if (action == 1 && held[slot] == value) held[slot] = 0;
    else __builtin_trap();
    return 0;
}

static void step(word *context) {
    if (context != ctx || *ctx || held[NODE] || held[OP] || held[WIDTH] != (word)&width) __builtin_trap();
    if (++calls == stop) *ctx = 2;
}

word *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    if (kind != 2 || data || count || extra != 2) __builtin_trap();
    step(context);
    return &i128;
}

word coil_native_eq(word *context, word *a, word *b) {
    if (a != &width || b != &i128) __builtin_trap();
    step(context);
    return *a == *b;
}

word panic(word *context, word why, word site) {
    (void)site;
    if (context != ctx || queued || why != reason) __builtin_trap();
    *ctx = 2;
    ++reports;
    return 0;
}

word queue_cleanup(word *context, word *words, word count) {
    if (context != ctx || !*ctx || !reports || queued++ || count != HOMES) __builtin_trap();
    for (word i = 0; i < count; ++i) {
        if (words[i] != held[i] || !!held[i] != (i == expected_slot)) __builtin_trap();
        held[i] = 0;
    }
    return 0;
}

static int check(int result, word failures) {
    *ctx = calls = reads = reports = queued = acquired = 0;
    return needs_loop(ctx, nodes, types) != result || held[WIDTH] || held[NODE] || held[OP] ||
           reports != failures || queued != !!failures || reads != 2;
}

int main(void) {
    nodes[0] = (word)other;
    nodes[1] = (word)apply;
    apply[3] = (word)op;
    types[0] = (word)&width;
    for (op[1] = 0; op[1] < 27; ++op[1]) {
        int divides = op[1] >= 21 && op[1] <= 24;
        for (width = 0; width < 25; ++width) {
            if (check(divides && width == 2, 0) || calls != (divides ? 2UL : 0UL)) return 1;
            if (acquired != (divides ? 4UL : 3UL)) return 2;
        }
    }
    op[1] = 24;
    width = 2;
    // Only the I128 singleton allocation and Width comparison can fail.
    expected_slot = WIDTH;
    for (stop = 1; stop <= 2; ++stop)
        if (check(0, 1) || calls != stop) return 3;
    stop = 0;
    expected_slot = NODE;
    apply[0] = 2;
    if (check(0, 1)) return 4;
    apply[0] = 3;
    apply[2] = 2 << 8;
    if (check(0, 1)) return 5;
    apply[2] = 3 << 8;
    expected_slot = OP;
    op[0] = 2; // Malformed operator while the Binary payload is live.
    if (check(0, 1)) return 6;
    op[0] = 3;
    apply[4] = 1;
    expected_slot = HOMES;
    reason = 5;
    if (check(0, 1)) return 7;
    op[1] = 0;
    return check(0, 0); // A non-division never indexes the type table.
}
