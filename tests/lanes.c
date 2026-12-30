// The helper owns the choice between packed and boxed vector storage.
// Its second result is valid only on success and until the next call.
typedef unsigned long word;
typedef struct { word lo, hi; } Pair;
extern word choice_or(word *, word *, word);
extern Pair choice(word *, word *, word);
extern word sum_pair(word *, word *, word);
extern double weighted(word *, word *, word);
extern double fraction(word *, word *, word);

static word ctx[5], data[2], calls, fail, reports, cause, retains, drops;
extern word *make_pairs(word *, word, word);
extern word *make_options(word *, word);
extern word append_pair(word *, word *, word, word);
extern word replace_pair(word *, word *, word, word);
extern word *build_pairs(word *, word);
extern word *collect_pairs(word *, word *);
extern word *maybe_pairs(word *, word *, word);
extern word save_pairs(word *, word *, word, word *);
extern word save_options(word *, word *, word, word *);
extern word *build_line(word *, word *);
extern _Bool matches_choice(word *, word *, word, word);
extern _Bool update_matches(word *, word *, word, word *);
extern word refresh_table(word *, word *, word, word *);
extern word clear_cell(word *, word *, word, word);
extern word reset_table(word *, word *, word, word *);
extern word save_table(word *, word *, word, word *);
extern word save_line(word *, word *, word, word *);
extern word *collect_adjusted(word *, word *, word *);
static word adjustment[] = {3, 1, 2 << 8, 0, 0};
extern word *collect_options(word *, word *);
extern word *gather_choices(word *, word *, word *);
extern word *select_choices(word *, word *, word *);
static word saving, boxed, stored, freed, empty_input;
static word line[5], before[3], from_field, pinned, unpinned;
extern word schedule(word *, word *, word, word *);
static word scheduling, marked, updated, queue, stage;
static word table[6], to_field, unique, acquired, dropped;
static word refreshing, outer, inner, fetched;
static word comparing, lhs[2], rhs[2], keeps, releases;
static word cell, detached, retained, released_row;
static word result[4], writes, owners, built, cleaned, queued;
static word selecting, held, released, pushed, pending[2];
static word input[3] = {23, (word)-7, 42}, reserves, reads;
word coil_native_cow_index(word *context, word *array, word index) {
    if (!cell || context != ctx || *ctx || array != &outer || !unique || index ||
        detached++) __builtin_trap();
    // Require a fresh field load and a fresh index after detachment.
    table[3] = (word)data;
    if (fail == 2) *ctx = 2;
    return (word)&outer;
}

word coil_native_array_push(word *context, word *array, word value) {
    if (!scheduling || context != ctx || *ctx || array != &queue || value != line[3] || stage != 1)
        __builtin_trap();
    stage = 2;
    if (fail == 22) *ctx = 2;
    return (word)array;
}

word coil_native_cow_field(word *context, word *object, word slot) {
    if (scheduling && slot) {
        if (context != ctx || *ctx || object != table || freed != !line[3]) __builtin_trap();
        if (slot == 2 && stage == 0) {
            table[5] = (word)&queue;
            stage = 1;
            if (fail == 21) *ctx = 2;
        } else if (slot == 1 && stage == 2) {
            table[4] = (word)&updated;
            stage = 3;
            if (fail == 23) *ctx = 2;
        } else __builtin_trap();
        return (word)object;
    }
    if (cell) {
        if (context != ctx || *ctx || object != table || slot || unique++ ||
            table[3] != (word)before) __builtin_trap();
        table[3] = (word)&outer;
        if (fail == 1) *ctx = 2;
        return (word)object;
    }
    if (!to_field || context != ctx || *ctx || object != table || slot || unique++ ||
        !unpinned || boxed || table[3] != (word)before) __builtin_trap();
    table[3] = (word)data;
    if (fail == 9) *ctx = 2;
    if (fail == 10) table[2] = 0;
    return (word)object;
}

word coil_native_host(word *context, word id, word layout, word *args, word count) {
    if (context != ctx || *ctx || id != 113 || layout || count != 2 ||
        args[0] != (word)result || args[1] != (empty_input ? 0UL : 3UL) || built) __builtin_trap();
    if (from_field) {
        if (line[4] != (word)before || pinned) __builtin_trap();
        // Force a second field load, including its layout check.
        line[4] = (word)input;
        if (fail == 8) line[2] = 0;
    }
    ++reserves;
    if (fail == 3) *ctx = 2;
    return 0;
}
word coil_native_index(word *context, word *array, word index) {
    if (scheduling && array == &marked) {
        if (context != ctx || *ctx || index != line[3] || stage || freed != !line[3]) __builtin_trap();
        return marked;
    }
    if (cell) {
        if (context != ctx || *ctx || array != data || index || !detached || fetched++)
            __builtin_trap();
        return (word)&inner;
    }
    if (refreshing && (array == &outer || array == data)) {
        if (context != ctx || *ctx || index || fetched++ || acquired || pinned ||
            (array == data ? !freed : unique)) __builtin_trap();
        return (word)&inner;
    }
    if (context != ctx || *ctx || array != input || index != built || index >= 3 || !reserves)
        __builtin_trap();
    ++reads;
    return input[index];
}
word queue_cleanup(word *context, word *words, word count) {
    if (context != ctx || !*ctx || !reports || cleaned++) __builtin_trap();
    if (cell) {
        if (count != (cell == 1 ? 1UL : 4UL)) __builtin_trap();
        for (word i = 0; i < count; ++i)
            if (words[i] != (i == cell - 1 && retained ? (word)&inner : 0)) __builtin_trap();
    } else if (from_field) {
        if (count != (selecting ? 4UL : 2UL) || words[1] != (pinned ? (word)input : acquired ? (word)data : 0) ||
            (selecting && (words[2] || words[3]))) __builtin_trap();
    } else if (selecting) {
        if (count != 3 || words[1] != pending[0] || words[2] != pending[1]) __builtin_trap();
    } else if (count != 1) __builtin_trap();
    queued = words[0];
    return 0;
}
word coil_native_alloc(word *context, word kind, word *words, word count, word extra) {
    if (context != ctx || *ctx || kind != 8 || extra) __builtin_trap();
    if (!count) {
        if (words) __builtin_trap();
        built = 0;
        if (fail == 1) *ctx = 2;
        return (word)result;
    }
    if (count != 4) __builtin_trap();
    for (int i = 0; i < 4; i++) result[i] = words[i];
    if (fail) *ctx = 2;
    return (word)result;
}
word coil_native_lane_push(word *context, word *array, word x, word y, word t, word p, word u) {
    if (context != ctx || *ctx || t || u) __builtin_trap();
    if (selecting == 3) {
        if (array != result + built || p != 2 || built >= 3) __builtin_trap();
        word some = (long)input[built] > 0;
        if (adjustment[3]) {
            word d = adjustment[3];
            if ((long)input[built] < 0) d = (word)(long)(int)d;
            if (y != adjustment[1] || x != (y ? input[built] + d : 0)) __builtin_trap();
        } else if (x != (some ? input[built] : 0) || y != some) __builtin_trap();
        if (fail == 5 && built == 1) { *ctx = 2; return 0; }
        return (word)(result + ++built);
    }
    if (selecting == 2) {
        if (array != result + built || p != 2 || built >= 3 || released != 2 * built) __builtin_trap();
        if (input[built] == 0) {
            if (held != 2 || x != data[0] || y != data[1]) __builtin_trap();
        } else {
            if (held || x != (input[built] == (word)-1) || y != ((long)input[built] < 0))
                __builtin_trap();
            pending[0] = x;
            pending[1] = y;
        }
        if (fail == 5 && built == 1) { *ctx = 2; return 0; }
        return (word)(result + ++built);
    }
    if (selecting) {
        if (array != result + built || p != 2 || x != data[0] || y != data[1] ||
            held != released + 2) __builtin_trap();
        ++pushed;
        if (fail == 5 && built == 1) { *ctx = 2; return 0; }
        return (word)(result + ++built);
    }
    if (p) __builtin_trap();
    if (array != data) {
        // Move the handle on each success to expose stale loop inputs.
        if (array != result + built || built >= 3) __builtin_trap();
        if (reserves ? (x != input[built] || y != x) : (x != built || y != 3)) __builtin_trap();
        if (fail == 2 && built == 1) {
            *ctx = 2;
            return 0;
        }
        return (word)(result + ++built);
    }
    ++writes;
    if (fail) *ctx = 2;
    else { data[0] = x; data[1] = y; }
    return (word)array;
}
word coil_native_lane_store(word *context, word *array, word i, word x, word y, word t, word p, word u) {
    if (cell) {
        if (context != ctx || *ctx || array != &inner || !retained || i || x || y ||
            t || p != 2 || u || stored++) __builtin_trap();
        if (fail == 5) *ctx = 2;
        return 0;
    }
    if (i) __builtin_trap();
    coil_native_lane_push(context, array, x, y, t, p, u);
    return 1;
}

word coil_native_lanes_to_words(word *context, word *row, word tags, word payload, word units) {
    if (to_field && (!unique || acquired)) __builtin_trap();
    if (from_field && (pinned || !unpinned)) __builtin_trap();
    if (!saving || context != ctx || *ctx || built != (empty_input ? 0UL : 3UL) ||
        row != result + built ||
        tags || payload != (selecting ? 2UL : 0UL) || units || boxed++) __builtin_trap();
    if (fail == 6) *ctx = 2;
    return (word)row;
}

word coil_native_store_index(word *context, word *array, word index, word *row) {
    if (scheduling && array == &updated) {
        if (context != ctx || *ctx || index != line[3] || (word)row != 1 || stage != 3) __builtin_trap();
        stage = 4;
        if (fail == 25) *ctx = 2;
        return (word)array;
    }
    if (to_field && (!acquired || dropped)) __builtin_trap();
    if (!saving || context != ctx || *ctx || array != data || index || row != result + built ||
        !boxed || stored++ || freed) __builtin_trap();
    if (fail == 7) *ctx = 2;
    return (word)array;
}

word coil_native_len(word *array) {
    if (scheduling && array == &marked && !stage && !*ctx) return fail == 20 ? 0 : 2;
    if (scheduling && array == &updated && stage == 3 && !*ctx) return fail == 24 ? 0 : 2;
    if (cell) {
        if (*ctx) __builtin_trap();
        if (array == before && !unique) return 1;
        if (array == data && detached) return fail != 3;
        if (array == &inner && retained) return fail != 4;
        __builtin_trap();
    }
    if (comparing && array == lhs && !*ctx) return 2;
    if (refreshing && !*ctx) {
        if (array == &outer || (array == data && freed)) return 1;
        if (array == &inner) return fail == 12 ? 0 : 1;
        if (array == before && fail == 11) return 0;
    }
    if (to_field && array == data && !acquired) __builtin_trap();
    if (from_field && array == before && !*ctx && line[4] == (word)before) return 3;
    if (from_field && array == input && !pinned) __builtin_trap();
    if (!*ctx && array == input) return empty_input ? 0 : (fail == 4 && reads == 1 ? 1 : 3);
    if (*ctx || array != data) __builtin_trap();
    return 1;
}

word coil_native_lane_index(word *context, word *array, word index) {
    if (comparing) {
        if (context != ctx || *ctx || array != lhs || index > 1) __builtin_trap();
        word *pair = index ? rhs : lhs;
        ctx[4] = pair[1];
        return pair[0];
    }
    if (refreshing) {
        if (context != ctx || *ctx || array != &inner || index || fetched != 1) __builtin_trap();
        if (fail == 13) *ctx = 2;
        ctx[4] = fail == 14 ? 0 : 1;
        return unique ? 47 : 29;
    }
    if (context != ctx || *ctx || array != data || index) __builtin_trap();
    ++calls;
    ctx[4] = data[1];
    if (fail == 1) *ctx = 2;
    return data[0];
}

word coil_native_rc(word *context, word value, word action) {
    if (context != ctx || *ctx) __builtin_trap();
    if (cell) {
        if (value != (word)&inner || !fetched || action != retained || released_row ||
            (action && !stored)) __builtin_trap();
        retained = !action;
        released_row = action;
        return 0;
    }
    if (comparing) {
        if (action == 0) {
            if (keeps >= 2 || value != rhs[keeps++]) __builtin_trap();
        } else if (action != 1 || keeps != 2 || releases >= 2 ||
                   value != rhs[1 - releases++]) __builtin_trap();
        return 0;
    }
    if (to_field && value == (word)data) {
        if (!unique || !boxed || !unpinned || dropped || action != acquired ||
            (action && !stored)) __builtin_trap();
        acquired = !action;
        dropped = action;
        return 0;
    }
    if (from_field && value == (word)input) {
        if (action != pinned || unpinned) __builtin_trap();
        pinned = !action;
        unpinned = action;
        return 0;
    }
    if (!action && value == (word)result) { ++owners; return 0; }
    if (saving && action == 1 && value == (word)(result + built)) {
        if (!stored || (to_field && !dropped) || freed++) __builtin_trap();
        return 0;
    }
    if (selecting == 3) __builtin_trap();
    if (selecting == 2) {
        if (!action) {
            if (held >= 2 || value != data[held]) __builtin_trap();
            pending[held++] = value;
        } else {
            if (action != 1 || released >= built * 2 || value != pending[released % 2])
                __builtin_trap();
            pending[released++ % 2] = 0;
        }
        return 0;
    }
    if (selecting) {
        if (!action) {
            if (held >= released + 2 || value != data[held % 2]) __builtin_trap();
            pending[held++ % 2] = value;
        } else {
            if (action != 1 || held <= released || value != pending[released % 2] ||
                pushed * 2 != held) __builtin_trap();
            pending[released++ % 2] = 0;
        }
        ctx[4] = 123;
        return 0;
    }
    if (action == 1) {
        if (retains != 2 || value != data[1] || drops++) __builtin_trap();
    } else if (action || retains >= 2 || value != data[retains++]) __builtin_trap();
    ctx[4] = 123;
    return 0;
}

word panic(word *context, word reason, word site) {
    (void)site;
    if (context != ctx || (!reason && !*ctx && !from_field)) __builtin_trap();
    if (reports++ && !(selecting && reports == 2 && cause == (adjustment[3] ? 1UL : 5UL) && !reason)) __builtin_trap();
    cause = reason;
    *ctx = 2;
    return 0;
}

int main(void) {
    data[0] = 42;
    data[1] = 1;
    Pair p = choice(ctx, data, 0);
    if (retains != 2 || p.lo != 42 || p.hi != 1 || sum_pair(ctx, data, 0) != 43) return 1;
    data[0] = 0xbfe0000000000000UL;
    data[1] = 3;
    if (fraction(ctx, data, 0) != 2.5) return 2;
    data[1] = 0x3fc0000000000000UL;
    data[0] = 257;
    if (weighted(ctx, data, 0) != 0.125) return 3;
    data[0] = 3;
    if (weighted(ctx, data, 0) != -1.0 || reports || calls != 5) return 4;
    if (sum_pair(ctx, data, ~0UL) || cause != 5 || reports != 1 || calls != 5) return 5;
    *ctx = reports = 0;
    fail = 1;
    p = choice(ctx, data, 0);
    if (p.lo || p.hi || cause || reports != 1 || calls != 6 || retains != 2) return 6;
    *ctx = fail = reports = retains = 0;
    data[0] = 123;
    data[1] = 1;
    if (choice_or(ctx, data, 0) != 123 || drops != 1) return 7;
    data[0] = data[1] = retains = drops = 0;
    if (choice_or(ctx, data, 0) != (word)-17 || drops != 1 || reports) return 8;
    if (make_pairs(ctx, 3, 5) != result || result[0] != 3 || result[1] != 5 ||
        result[2] != 5 || result[3] != 3 || owners != 1) return 9;
    if (make_options(ctx, 13) != result || result[0] != 13 || result[1] != 1 ||
        result[2] || result[3] || owners != 2) return 10;
    if (append_pair(ctx, data, 11, 12) || data[0] != 11 || data[1] != 12) return 11;
    if (replace_pair(ctx, data, 0, 9) || data[0] != 9 || data[1] != 9 || reports) return 12;
    if (replace_pair(ctx, data, ~0UL, 8) || reports != 1 || cause != 5 || writes != 2) return 13;
    *ctx = reports = 0;
    fail = 1;
    if (make_pairs(ctx, 2, 1) || reports != 1 || cause || owners != 2) return 14;
    *ctx = reports = 0;
    if (append_pair(ctx, data, 3, 4) || reports != 1 || cause || writes != 3) return 15;
    *ctx = reports = 0;
    if (replace_pair(ctx, data, 0, 4) || reports != 1 || cause || writes != 4) return 16;
    *ctx = reports = fail = 0;
    if (build_pairs(ctx, 0) != result || owners != 3 || built) return 17;
    if (build_pairs(ctx, 3) != result + 3 || owners != 4 || reports || cleaned) return 18;
    fail = 1;
    if (build_pairs(ctx, 3) || reports != 1 || cause || owners != 4 || cleaned != 1 || queued) return 19;
    *ctx = reports = cleaned = 0;
    fail = 2;
    if (build_pairs(ctx, 3) || reports != 1 || cause || owners != 5 || cleaned != 1 ||
        queued != (word)(result + 1)) return 20;
    *ctx = reports = cleaned = 0;
    fail = 3;
    if (collect_pairs(ctx, input) || reports != 1 || cause || reserves != 1 || reads ||
        cleaned != 1 || queued != (word)result) return 21;
    *ctx = reports = cleaned = 0;
    fail = 4;
    if (collect_pairs(ctx, input) || reports != 1 || cause != 5 || reserves != 2 || reads != 1 ||
        cleaned != 1 || queued != (word)(result + 1)) return 22;
    *ctx = reports = cleaned = fail = 0;
    if (collect_pairs(ctx, input) != result + 3 || reserves != 3 || reads != 4 ||
        owners != 8 || reports || cleaned) return 23;
    // A branch can return a fresh empty vector without entering the loop.
    // A null input makes any speculative length read fail the test.
    if (maybe_pairs(ctx, 0, 0) != result || reserves != 3 || reads != 4 ||
        owners != 9 || built || reports || cleaned) return 31;
    fail = 1;
    if (maybe_pairs(ctx, 0, 0) || reports != 1 || cause || owners != 9 ||
        cleaned != 1 || queued) return 32;
    *ctx = reports = cleaned = 0;
    fail = 3;
    if (maybe_pairs(ctx, input, 1) || reports != 1 || cause || owners != 10 ||
        reserves != 4 || reads != 4 || cleaned != 1 || queued != (word)result) return 33;
    *ctx = reports = cleaned = 0;
    fail = 2;
    if (maybe_pairs(ctx, input, 1) || reports != 1 || cause || owners != 11 ||
        reserves != 5 || reads != 6 || cleaned != 1 || queued != (word)(result + 1)) return 34;
    *ctx = reports = cleaned = fail = 0;
    if (maybe_pairs(ctx, input, 1) != result + 3 || reserves != 6 || reads != 9 ||
        owners != 12 || reports || cleaned) return 35;
    selecting = 1;
    input[0] = input[1] = input[2] = 0;
    data[0] = 71;
    data[1] = 1;
    if (select_choices(ctx, input, data) != result + 3 || reports || cleaned ||
        held != 6 || released != 6 || pushed != 3) return 24;
    input[1] = 1;
    if (select_choices(ctx, input, data) || reports != 2 || cleaned != 1 ||
        queued != (word)(result + 1) || held != 8 || released != 8 || pushed != 4) return 25;
    *ctx = reports = cleaned = input[1] = 0;
    fail = 5;
    if (select_choices(ctx, input, data) || reports != 1 || cause || cleaned != 1 ||
        queued != (word)(result + 1) || held != 12 || released != 10 || pushed != 6) return 26;
    *ctx = fail = reports = cleaned = held = released = 0;
    selecting = 2;
    input[0] = (word)-2;
    input[1] = (word)-1;
    if (gather_choices(ctx, input, data) != result + 3 || reports || cleaned ||
        held != 2 || released != 6) return 27;
    held = released = 0;
    input[0] = 1;
    fail = 5;
    if (gather_choices(ctx, input, data) || reports != 1 || cause || cleaned != 1 ||
        queued != (word)(result + 1) || held || released != 2) return 28;
    // A numeric payload can have the exact address of a live object.
    // It must reach the append but never a release or cleanup word.
    *ctx = fail = reports = cleaned = pending[0] = pending[1] = 0;
    selecting = 3;
    input[0] = (word)-1;
    input[1] = (word)data;
    input[2] = 0x7fffffffffffffffUL;
    if (collect_options(ctx, input) != result + 3 || reports || cleaned) return 29;
    fail = 5;
    if (collect_options(ctx, input) || reports != 1 || cause || cleaned != 1 ||
        queued != (word)(result + 1)) return 30;
    // Reach the same raw address through a matched field, a phi and an add.
    adjustment[3] = (word)data - 5;
    input[1] = 5;
    input[2] = 10;
    for (word test = 0; test < 3; ++test) {
        *ctx = fail = reports = cause = cleaned = queued = 0;
        adjustment[1] = test != 0;
        if (test == 2) fail = 5;
        word *out = collect_adjusted(ctx, input, adjustment);
        if (out != (fail ? 0 : result + 3) || reports != !!fail || cause ||
            cleaned != !!fail || queued != (fail ? (word)(result + 1) : 0)) return 44;
    }
    // Checked addition in the producer fails before the second append.
    *ctx = fail = reports = cause = cleaned = queued = 0;
    input[1] = 0x7fffffffffffffffUL;
    if (collect_adjusted(ctx, input, adjustment) || built != 1 || reports != 2 ||
        cause || cleaned != 1 || queued != (word)(result + 1)) return 45;
    adjustment[3] = 0;
    input[1] = (word)data;
    input[2] = 0x7fffffffffffffffUL;
    saving = 1;
    for (word options = 0; options < 2; ++options) {
        selecting = options ? 3 : 0;
        for (word test = 0; test < 5; ++test) {
            empty_input = test == 4;
            word failed = test > 0 && !empty_input;
            *ctx = reports = cause = cleaned = queued = boxed = stored = freed = 0;
            fail = test == 1 ? 6 : test == 3 ? 7 : 0;
            word index = test == 2 ? ~0UL : 0;
            word value = options ? save_options(ctx, data, index, input)
                                 : save_pairs(ctx, data, index, input);
            if (value || boxed != 1 || freed != !failed || stored != (!failed || test == 3) ||
                cleaned != failed || reports != failed || cause != (index ? 5 : 0) ||
                queued != (failed ? (word)(result + 3) : 0)) return 36;
        }
    }
    from_field = 1;
    empty_input = 0;
    for (word options = 0; options < 2; ++options) {
        saving = options;
        selecting = options ? 3 : 0;
        for (word test = 0; test < 4; ++test) {
            *ctx = reports = cause = cleaned = queued = boxed = stored = freed = 0;
            pinned = unpinned = 0;
            line[0] = 2;
            line[2] = 2 << 8;
            line[4] = (word)before;
            fail = test == 1 ? 8 : test == 2 ? (options ? 5 : 2) : 0;
            word *object = test == 3 ? 0 : line;
            word value = options ? save_line(ctx, data, 0, object) : (word)build_line(ctx, object);
            if (value != (!test && !options ? (word)(result + 3) : 0) ||
                reports != !!test || cleaned != !!test || cause || pinned != (test == 2) ||
                unpinned != !test || stored != (options && !test) || freed != stored ||
                queued != (test == 1 ? (word)result : test == 2 ? (word)(result + 1) : 0))
                return 37;
        }
    }
    to_field = 1;
    for (word test = 0; test < 6; ++test) {
        *ctx = reports = cause = cleaned = queued = boxed = stored = freed = 0;
        pinned = unpinned = unique = acquired = dropped = 0;
        line[2] = 2 << 8;
        line[4] = (word)before;
        table[0] = 2;
        table[2] = 1 << 8;
        table[3] = (word)before;
        // Fail COW, boxing, field validation, bounds, then the store.
        fail = test == 1 ? 9 : test == 2 ? 6 : test == 3 ? 10 : test == 5 ? 7 : 0;
        if (save_table(ctx, table, test == 4 ? ~0UL : 0, line) || unique != 1 ||
            boxed != (test != 1) || stored != (!test || test == 5) || freed != !test ||
            pinned || !unpinned || acquired != (test >= 4) || dropped != !test ||
            reports != !!test || cleaned != !!test || cause != (test == 4 ? 5 : 0) ||
            queued != (test ? (word)(result + 3) : 0)) return 38;
    }
    // The common read runs either after releasing both owners or
    // without entering the builder at all. No stale handle may escape.
    refreshing = 1;
    for (word rebuild = 0; rebuild < 2; ++rebuild) {
        for (word test = 0; test < 6; ++test) {
            if (rebuild && (test == 1 || test == 2)) continue;
            *ctx = reports = cause = cleaned = queued = boxed = stored = freed = 0;
            pinned = unpinned = unique = acquired = dropped = fetched = 0;
            line[3] = !rebuild;
            line[4] = (word)before;
            table[3] = rebuild ? (word)before : (word)&outer;
            fail = test == 1 ? 11 : test >= 3 ? test + 9 : 0;
            word value = refresh_table(ctx, table, test == 2 ? 1 : 0, line);
            word error = test >= 2 && test <= 4;
            word expected = error ? 0 : test == 1 ? (word)-21 : test == 5 ? (word)-33 :
                            rebuild ? 47 : 29;
            if (value != expected || unique != rebuild || freed != rebuild || pinned || acquired ||
                fetched != (test != 1 && test != 2) || reports != error || cleaned != error ||
                queued || cause != (test == 2 || test == 3 ? 5 : 0)) return 39;
        }
    }
    refreshing = 0;
    scheduling = 1;
    table[2] = 3 << 8;
    for (word rebuild = 0; rebuild < 2; ++rebuild) {
        for (word test = 0; test < 8; ++test) {
            *ctx = reports = cause = cleaned = queued = boxed = stored = freed = stage = 0;
            pinned = unpinned = unique = acquired = dropped = 0;
            line[3] = !rebuild;
            line[4] = table[3] = table[5] = (word)before;
            table[4] = (word)&marked;
            marked = test == 1;
            fail = test < 2 ? 0 : test + 18;
            word expected[] = {4, 0, 0, 1, 2, 3, 3, 4};
            if (schedule(ctx, table, !rebuild, line) || stage != expected[test] ||
                freed != rebuild || unique != rebuild || reports != !!fail ||
                cleaned != !!fail || queued || cause != (fail == 20 || fail == 24 ? 5 : 0))
                return 43;
        }
    }
    scheduling = 0;
    refreshing = 1;
    table[2] = 1 << 8;
    // A raw integer that aliases an object address must never reach RC.
    *ctx = fail = reports = queued = cleaned = pinned = unpinned = acquired = unique = freed = 0;
    line[3] = 1;
    line[4] = (word)input;
    table[3] = (word)&outer;
    from_field = to_field = 0;
    input[0] = (word)data;
    built = fetched = 0;
    if (update_matches(ctx, table, 0, line) || reports || cleaned || fetched != 1) return 40;
    comparing = 1;
    for (word flags = 0; flags < 8; ++flags) {
        keeps = releases = 0;
        lhs[0] = (word)input;
        lhs[1] = flags & 1;
        rhs[0] = flags & 4 ? (word)data : lhs[0];
        rhs[1] = (flags >> 1) & 1;
        word expected = lhs[1] == rhs[1] && (!lhs[1] || lhs[0] == rhs[0]);
        if (matches_choice(ctx, lhs, 0, 1) != expected || keeps != 2 || releases != 2 ||
            reports || cleaned) return 41;
    }
    for (cell = 1; cell <= 2; ++cell) {
        for (fail = 0; fail <= 5; ++fail) {
            *ctx = reports = cause = cleaned = queued = unique = detached = fetched = 0;
            retained = released_row = stored = 0;
            line[4] = table[3] = (word)before;
            word value = cell == 1 ? clear_cell(ctx, table, 0, 0) : reset_table(ctx, table, 0, line);
            if (value || reports != !!fail || cleaned != !!fail || unique != 1 ||
                detached != (fail != 1) || fetched != (!fail || fail >= 4) ||
                stored != (!fail || fail == 5) || released_row != !fail ||
                retained != (fail >= 4) || cause != (fail == 3 || fail == 4 ? 5 : 0))
                return 42;
        }
    }
    return 0;
}
