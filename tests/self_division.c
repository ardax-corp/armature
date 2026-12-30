// Exercise the real wide division prepass, including the handoff from
// a retained Apply node to the separately retained Binary payload.
typedef unsigned long word;
#if defined(__clang__)
extern _Bool needs_loop(word *, word *, word *) __asm__("armature::wide_div::needs_loop");
#else
extern _Bool needs_loop(word *, word *, word *) __asm__("\"armature::wide_div::needs_loop\"");
#endif

static word ctx[1], nodes[2], types[1], op, width, tags[25];
static word other[] = {3, 0, 0}, apply[] = {3, 6, 3 << 8, 0, 0, 0};
static word held[3], calls, stop, reports, queued, reason, reads;

word coil_native_len(word *array) {
    if (*ctx || (array != nodes && array != types)) __builtin_trap();
    return array == nodes ? 2 : 1;
}

word coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || held[0] || held[1] || held[2]) __builtin_trap();
    if (array == nodes && index == reads && reads < 2) ++reads;
    else if (array != types || index || reads != 2) __builtin_trap();
    return array[index];
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx || !value) __builtin_trap();
    word slot = value == (word)&op ? 0 : value == (word)&width ? 1 : 2;
    if (!action && !held[slot]) {
        if (slot == 0 && held[2] != (word)apply) __builtin_trap();
        held[slot] = value;
    } else if (action == 1 && held[slot] == value) held[slot] = 0;
    else __builtin_trap();
    return 0;
}

static void step(word *context) {
    if (context != ctx || *ctx || held[2] || !!held[0] == !!held[1]) __builtin_trap();
    if (++calls == stop) *ctx = 2;
}

word *coil_native_alloc(word *context, word kind, word data, word count, word extra) {
    if (kind != 2 || data || count || extra >= 25) __builtin_trap();
    step(context);
    return &tags[extra];
}

word coil_native_eq(word *context, word *a, word *b) {
    if ((word)a != (held[0] | held[1]) || *b >= 25 || b != &tags[*b]) __builtin_trap();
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
    if (context != ctx || !*ctx || !reports || queued++ || count != 3) __builtin_trap();
    for (word i = 0; i < count; ++i) {
        if (words[i] != held[i]) __builtin_trap();
        held[i] = 0;
    }
    return 0;
}

static int check(int result, word failures) {
    *ctx = calls = reads = reports = queued = 0;
    return needs_loop(ctx, nodes, types) != result || held[0] || held[1] || held[2] ||
           reports != failures || queued != !!failures || reads != 2;
}

int main(void) {
    nodes[0] = (word)other;
    nodes[1] = (word)apply;
    apply[3] = (word)&op;
    types[0] = (word)&width;
    for (word i = 0; i < 25; ++i) tags[i] = i;
    for (op = 0; op < 27; ++op)
        for (width = 0; width < 4; ++width)
            if (check(op >= 21 && op <= 24 && width == 2, 0)) return 1;
    op = 24;
    width = 2;
    for (stop = 1; stop <= 10; ++stop)
        if (check(0, stop <= 8 ? 2 : 1) || calls != stop) return 2;
    stop = 0;
    apply[0] = 2;
    if (check(0, 1)) return 3;
    apply[0] = 3;
    apply[2] = 2 << 8;
    if (check(0, 1)) return 4;
    apply[2] = 3 << 8;
    apply[4] = 1;
    reason = 5;
    if (check(0, 1)) return 5;
    op = 0;
    return check(0, 0); // A non-division never indexes the type table.
}
