// Each successful pointer append owns one reference, including aliases.
// A failed append leaves the old handle and its elements untouched.
typedef unsigned long word;
extern word *index_buffers(word *, word, word *);
extern word *repeat_buffer(word *, word, word *);
extern word *alternate(word *, word, word *, word *);
extern word *index_owned(word *, word, word *) __asm__("index_buffers$own");
extern word *repeat_owned(word *, word, word *) __asm__("repeat_buffer$own");
extern word *alternate_owned(word *, word, word *, word *) __asm__("alternate$own");
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static word ctx[5], ids[4], items[7], object[6], owners[2], *entries[6];
static word bulk, length, paired, alias, step, fail, nids, nitems, reports, queues, kept, copied;

static word consuming, dropped;

static word inputs(void) {
    return consuming ? (paired || bulk ? 1 : 2) : 0;
}
static word *argument(word i) {
    return owners + (alias ? 0 : i);
}
// Keep an independent sentinel reference throughout the call.
static void setup(void) {
    owners[0] = owners[1] = 1;
    dropped = 0;
    for (word i = 0; i < inputs(); ++i) ++*argument(i);
}
static void drop(word *v) {
    CHECK(dropped < inputs() && v == argument(dropped) && *v > 1);
    --*v;
    ++dropped;
}

static int failed(void) {
    if (++step != fail) return 0;
    *ctx = 2;
    return 1;
}
word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !data);
    failed();
    if (kind == 3) {
        CHECK(dropped == inputs());
        CHECK(paired && nids == 3 && nitems == 3 && n == 3 && tag >> 32 == 41);
        return object;
    }
    CHECK(!kind && !n && tag == (paired && step == 1 ? 1 : 2));
    return tag == 1 ? ids : items;
}
word coil_native_rc(word *c, word *v, word action) {
    CHECK(c == ctx && !*ctx && action <= 1);
    if (v == owners || v == owners + 1) {
        CHECK(action == 1 && (bulk ? nitems == length : nitems == (paired ? 3 : 6)));
        drop(v);
    } else if (v == ids + 3) {
        CHECK(paired && kept == 3 && copied == action);
        if (action) CHECK(object[4] == (word)v && object[5] == (word)(items + 3));
        ++copied;
    } else {
        CHECK(!action && (v == ids || v == items || v == object));
        ++kept;
    }
    return 0;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && !layout);
    if (id == 175) {
        CHECK(bulk && kept == 1 && step == 2 && n == 3 && length == 5);
        CHECK(a[0] == (word)items && a[1] == (word)owners && a[2] == length);
        if (!failed()) {
            while (nitems < length) {
                entries[nitems++] = owners;
                ++owners[0];
            }
        }
        // The helper fills in place. Its result is not a new handle.
        return 0;
    }
    CHECK(id == 113 && n == 2 && a[1] == (bulk ? length : 3));
    CHECK(kept && a[0] == (word)(paired && kept == 1 ? ids : items));
    failed();
    return 0;
}
word *coil_native_array_push(word *c, word *v, word value) {
    CHECK(c == ctx && !*ctx && !bulk && kept == 1 + paired);
    if (paired && nids == nitems) {
        CHECK(nids < 3 && v == ids + nids && value == nids);
        if (!failed()) ++nids;
    } else {
        word *entry = owners + (paired || alias ? 0 : nitems % 2);
        CHECK(nitems < 6 && v == items + nitems && value == (word)entry);
        if (!failed()) {
            entries[nitems++] = entry;
            ++*entry;
        }
    }
    return v + 1;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail == step && reports == queues);
    ++reports;
    return 0;
}
static void release_items(void) {
    for (word i = 0; i < nitems; ++i) {
        CHECK(*entries[i] > 1);
        --*entries[i];
    }
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reports == ++queues);
    if (step <= 2 + 2 * paired && queues == 1) {
        CHECK(n == 1 && words[0] == (step % 2 ? 0 : (word)(paired && step == 2 ? ids : items)));
    } else {
        CHECK(n == 1 + paired + inputs());
        // Before object allocation the normal path has already released
        // the input. All earlier failures must queue every argument.
        CHECK(dropped == (paired && fail == 11 ? inputs() : 0));
        for (word i = 0; i < inputs(); ++i) {
            word v = words[1 + paired + i];
            if (i < dropped) CHECK(!v);
            else drop((word *)v);
        }
        if (paired) CHECK(words[0] == (fail > 2 ? (word)(ids + nids) : 0));
        CHECK(words[paired] == (fail > 2 + 2 * paired ? (word)(items + nitems) : 0));
        release_items();
    }
    return 0;
}
static void run(void) {
    for (fail = 0; fail <= (paired ? 11 : 8); ++fail) {
        *ctx = step = nids = nitems = reports = queues = kept = copied = 0;
        object[3] = object[4] = object[5] = 0;
        setup();
        word *v = paired ? (consuming ? index_owned : index_buffers)(ctx, 3, owners)
                         : (consuming ? alternate_owned : alternate)(ctx, 3, owners, argument(1));
        if (fail) {
            CHECK(!v && reports == queues && reports == (fail <= 2 + 2 * paired ? 2 : 1));
            CHECK(!copied && !object[4] && !object[5]);
        } else {
            CHECK(!reports && nitems == (paired ? 3 : 6));
            if (paired) {
                CHECK(v == object && object[3] == 3 && copied == 2);
            } else CHECK(v == items + 6);
            release_items();
        }
        CHECK(owners[0] == 1 && owners[1] == 1);
    }
}
static void fills(void) {
    bulk = 1;
    for (length = 0; length <= 5; length += 5) {
        for (fail = 0; fail <= (length ? 3 : 2); ++fail) {
            *ctx = step = nitems = reports = queues = kept = 0;
            setup();
            word *v = (consuming ? repeat_owned : repeat_buffer)(ctx, length, owners);
            if (fail) {
                CHECK(!v && reports == queues && reports == (fail == 3 ? 1 : 2));
            } else {
                CHECK(!reports && v == items && nitems == length && owners[0] == 1 + length);
                CHECK(step == (length ? 3 : 2));
                release_items();
            }
            CHECK(owners[0] == 1);
        }
    }
    bulk = 0;
}
int main(void) {
    for (consuming = 0; consuming <= 1; ++consuming) {
        alias = paired = 0;
        fills();
        run();
        alias = 1;
        run();
        paired = 1;
        run();
    }
    return 0;
}
