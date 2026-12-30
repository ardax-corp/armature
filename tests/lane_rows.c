// Model conversion in place and a pinned source whose share is a copy.
typedef unsigned long word;
extern word add_row(word *, word *, word *);
extern word add_pairs(word *, word *, word *);
extern word set_row(word *, word *, word, word *);
extern word row_value(word *, word *, word, word);

extern word clear_entry(word *, word *, word, word);
extern word fill_entry(word *, word *, word, word, word);
extern word change_pair(word *, word *, word, word);
extern word clear_option(word *, word *, word);

static word ctx[5], rows, source, copy, stage, stop, mask, held, reports, reason, cleaned;
static word reads, keeps, drops, editing, x, y;

static void step(word n) {
    if (*ctx || ++stage != n) __builtin_trap();
    if (stop == n) *ctx = 2;
}

word coil_native_lanes_to_words(word *context, word *row, word tags, word payload, word units) {
    if (context != ctx || tags || payload != mask || units ||
        row != (held ? &copy : &source)) __builtin_trap();
    step(held ? 3 : 1);
    return (word)row;
}

word coil_native_cow(word *context, word *row, word unique) {
    if (context != ctx || row != &source || unique || held) __builtin_trap();
    step(2);
    return (word)&copy;
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx) __builtin_trap();
    if (value == (word)&copy) {
        if (held != action || stage != (action ? 4 : 2)) __builtin_trap();
        held = !action;
    } else if (action) {
        if (action != 1 || keeps != 2 || value != 1 || drops++) __builtin_trap();
    } else if (value != (keeps++ ? 1UL : 42UL)) __builtin_trap();
    return 0;
}

word coil_native_array_push(word *context, word *outer, word *row) {
    if (context != ctx || outer != &rows || row != &copy || !held) __builtin_trap();
    step(4);
    return (word)outer;
}

word coil_native_store_index(word *context, word *outer, word index, word *row) {
    if (index) __builtin_trap();
    return coil_native_array_push(context, outer, row);
}

word coil_native_cow_index(word *context, word *outer, word index) {
    if (context != ctx || outer != &rows || held || !editing) __builtin_trap();
    step(1);
    if (index) *ctx = 2;
    if (!*ctx) step(2);
    return *ctx ? 0 : (word)&copy;
}

word coil_native_lane_store(word *context, word *row, word index, word lo, word hi,
                            word tags, word payload, word units) {
    if (context != ctx || row != &copy || index || lo != x || hi != y ||
        tags || payload != mask || units || held != editing) __builtin_trap();
    step(editing ? 4 : 1);
    return 0;
}

word coil_native_len(word *array) {
    if (editing) {
        if (!held || array != &copy) __builtin_trap();
        step(3);
    }
    if (*ctx || (array != &rows && array != &copy)) __builtin_trap();
    return 1;
}

word coil_native_index(word *context, word *outer, word index) {
    if (context != ctx || *ctx || outer != &rows || index) __builtin_trap();
    ++reads;
    return (word)&copy;
}

word coil_native_lane_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != &copy || index || reads != 1) __builtin_trap();
    ++reads;
    ctx[4] = 1;
    return 42;
}

word panic(word *context, word why, word site) {
    (void)site;
    if (context != ctx || (!why && !*ctx)) __builtin_trap();
    if (!reports++) reason = why;
    *ctx = 2;
    return 0;
}

word queue_cleanup(word *context, word *words, word count) {
    if (context != ctx || !*ctx || !reports || cleaned++ || count != 1 ||
        words[0] != (held ? (word)&copy : 0)) __builtin_trap();
    held = 0;
    return 0;
}

static void reset(void) {
    *ctx = stage = stop = reports = reason = cleaned = reads = keeps = drops = 0;
}

int main(void) {
    for (word op = 0; op < 3; ++op) {
        mask = op == 0 ? 0 : 2;
        for (word i = 0; i <= 4; ++i) {
            reset();
            stop = i;
            word result = op == 0 ? add_pairs(ctx, &rows, &source) :
                          op == 1 ? add_row(ctx, &rows, &source) :
                                    set_row(ctx, &rows, 0, &source);
            if (result || held || stage != (i ? i : 4) || reports != !!i ||
                cleaned != !!i || reason) return 1;
        }
    }
    reset();
    if (set_row(ctx, &rows, ~0UL, &source) || stage != 3 || held || reports != 1 ||
        reason != 5 || cleaned != 1) return 2;
    reset();
    if (row_value(ctx, &rows, 0, 0) != 42 || reads != 2 || keeps != 2 || drops != 1 ||
        reports || cleaned) return 3;
    for (word i = 0; i < 2; ++i) {
        reset();
        if (row_value(ctx, &rows, 1 - i, i) || reads != i || keeps || drops ||
            reports != 2 || reason != 5 || cleaned) return 4;
    }
    editing = 1;
    for (word op = 0; op < 3; ++op) {
        mask = op == 0 ? 0 : 2;
        x = op == 2 ? 42 : 0;
        y = op == 2;
        for (word failure = 0; failure < 4; ++failure) {
            reset();
            word i = failure == 1, j = failure == 2 ? ~0UL : 0;
            stop = failure == 3 ? 4 : 0;
            word result = op == 0 ? change_pair(ctx, &rows, i, j) :
                          op == 1 ? clear_entry(ctx, &rows, i, j) :
                                    fill_entry(ctx, &rows, i, j, x);
            if (held || result || reports != !!failure || cleaned != !!failure ||
                stage != (i ? 1 : j ? 3 : 4) || reason != (j ? 5 : 0)) return 5;
        }
    }
    editing = x = y = 0;
    reset();
    if (clear_option(ctx, &copy, 0) || stage != 1 || reports || cleaned) return 6;
    reset();
    if (clear_option(ctx, &copy, 1) || stage || reports != 1 || reason != 5 || cleaned) return 7;
    return 0;
}
