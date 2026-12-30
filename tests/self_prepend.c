// Specializations use the same MIR base name but distinct public symbols.
typedef unsigned long word;
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
#if defined(__clang__)
#define SYMBOL(s) __asm__(s)
#else
#define SYMBOL(s) __asm__("\"" s "\"")
#endif
typedef word *Prepend(word *, word *, word *);
extern Prepend nodes SYMBOL("coil::words::prepend$inst$armature::ir::Node");
extern Prepend widths SYMBOL("coil::words::prepend$inst$armature::ir::Width");
extern Prepend own_nodes SYMBOL("coil::words::prepend$inst$armature::ir::Node$own");
extern Prepend own_widths SYMBOL("coil::words::prepend$inst$armature::ir::Width$own");
static word owning, dropped;
static word ctx[5], handles[5], input[4], copies[4], tail, *items[4];
static word overflow, shorten;
static word count, step, fail, outer, reports, queues, copy, length, alias;
static word *source(word i) { return input + (alias ? 0 : i); }
static word *shared(word i) { return copy ? copies + i : source(i); }
static void setup(void) {
    *ctx = count = step = outer = reports = queues = dropped = 0;
    input[0] += owning;
    tail = 1 + owning;
}
static void check_balanced(void) {
    CHECK(!outer && tail == 1);
    for (word i = 0; i < 4; ++i) CHECK(input[i] == 1 && !copies[i]);
}
static int failed(void) {
    if (++step != fail) return 0;
    *ctx = 2;
    return 1;
}
word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !step && !kind && !data && !n && tag == 2);
    failed();
    return handles;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && outer && id == 113 && !layout && n == 2);
    CHECK(a[0] == (word)handles && a[1] == length + 1);
    failed();
    return 0;
}
word coil_native_len(word *v) {
    CHECK(!*ctx && v == &tail && tail == 1 + owning);
    if (overflow) return 0x7fffffffffffffffUL;
    if (shorten && count == 2) return 1;
    return length;
}
word *coil_native_index(word *c, word *v, word i) {
    CHECK(c == ctx && !*ctx && v == &tail && i < length && i + 1 == count);
    return source(count);
}
word *coil_native_cow(word *c, word *v, word unique) {
    CHECK(c == ctx && !*ctx && !unique && count <= length && v == source(count));
    failed();
    return shared(count);
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    if (v == handles) CHECK(!action && !outer++);
    else if (!action) {
        CHECK(count <= length && v == shared(count));
        ++*v;
    } else if (owning && !count) {
        // Release the head only once the shared copy has its own owner.
        CHECK(v == input && !dropped && step == 3 && *v == (copy ? 2UL : 3UL));
        CHECK(!copy || copies[0] == 1);
        dropped = 1;
        --*v;
    } else if (v == &tail) {
        CHECK(owning && dropped && count == length + 1 && tail == 2);
        --tail;
    } else {
        CHECK(count && v == items[count - 1] && *v >= 2);
        --*v;
    }
    return 0;
}
word *coil_native_array_push(word *c, word *v, word *item) {
    CHECK(c == ctx && !*ctx && v == handles + count && count <= length);
    CHECK(item == shared(count) && *item && dropped == owning);
    if (!failed()) {
        items[count++] = item;
        ++*item;
    }
    return v + 1;
}
static void release(word v) {
    CHECK(outer && v == (word)(handles + count));
    outer = 0;
    for (word i = 0; i < count; ++i) {
        CHECK(items[i] == shared(i) && *items[i]);
        --*items[i];
    }
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && reports == queues);
    if (overflow || shorten) {
        CHECK(!*ctx && reason == (overflow ? 1UL : 5UL));
        *ctx = 2;
    } else CHECK(*ctx && !reason && fail == step);
    ++reports;
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == ++queues);
    if (fail && fail <= 2 && queues == 1) {
        CHECK(n == 1);
        if (fail == 2) release(words[0]);
        else CHECK(!words[0]);
        return 0;
    }
    CHECK(n == 2 + 2 * owning);
    if (owning) {
        CHECK(dropped == (shorten || fail >= 4));
        CHECK(words[2] == (dropped ? 0 : (word)input));
        CHECK(words[3] == (word)&tail && tail == 2);
        if (!dropped) --input[0];
        --tail;
    }
    if (overflow || shorten) {
        CHECK(!words[1]);
        if (overflow) CHECK(!words[0] && !step);
        else {
            CHECK(count == 2);
            release(words[0]);
        }
        return 0;
    }
    if (fail > 2) release(words[0]);
    else CHECK(!words[0]);
    if (fail > 2 && !(fail & 1)) {
        CHECK(words[1] == (word)shared(count) && *shared(count));
        --*shared(count);
    } else CHECK(!words[1]);
    return 0;
}
static void run(Prepend *prepend) {
    for (fail = 0; fail <= 4 + 2 * length; ++fail) {
        setup();
        word *v = prepend(ctx, input, &tail);
        if (fail) CHECK(!v && reports == (fail <= 2 ? 2 : 1) && queues == reports);
        else {
            CHECK(v && !reports && count == length + 1 && step == 4 + 2 * length);
            release((word)v);
        }
        check_balanced();
    }
}
static void check_mode(void) {
    for (length = 0; length <= 3; length += 3)
        for (copy = 0; copy <= 1; ++copy)
            for (alias = 0; alias <= 1; ++alias) {
                run(owning ? own_nodes : nodes);
                run(owning ? own_widths : widths);
            }
    // Overflow before allocation and a stale upstream index proof.
    fail = 0;
    length = 3;
    alias = 0;
    copy = 1;
    for (overflow = 0; overflow <= 1; ++overflow) {
        shorten = !overflow;
        setup();
        CHECK(!(owning ? own_nodes : nodes)(ctx, input, &tail) && reports == 1 && queues == 1 && !outer);
        check_balanced();
    }
    overflow = shorten = 0;
}
int main(void) {
    for (word i = 0; i < 4; ++i) input[i] = 1;
    for (owning = 0; owning <= 1; ++owning) check_mode();
    return 0;
}
