// Format 35 runtime double. The helper supplies zeroed instance storage.
// A failing allocation returns no usable handle and must not gain owners.
typedef unsigned long word;
extern word *sample(word *, word, double, _Bool);
extern word *pair(word *, word *, word *);
extern word *record(word *, word *, word, _Bool);

extern word *empty(word *);
extern word *reading(word *, word, double, _Bool);
extern word *saved(word *, word *, word);

extern _Bool is_empty(word *, word *);
extern word reading_value(word *, word *, word);
extern double reading_float(word *, word *);

extern word saved_x(word *, word *);
extern word *saved_value(word *, word *, word *);

extern word optional_x(word *, word *);
extern word *optional_value(word *, word *, word *);
extern _Bool optional_empty(word *, word *);
extern word *maybe_sample(word *, word *, _Bool);
extern word result_x(word *, word);
extern word *result_error(word *, word, word *);

extern word outcome(word *, word *, word *, _Bool);
extern word *status(word *, word *, _Bool);

extern word *own_option(word *, word *, word *) __asm__("optional_value$own");
extern word *own_error(word *, word, word *) __asm__("result_error$own");

extern word *own_maybe(word *, word *, _Bool) __asm__("maybe_sample$own");
extern word own_outcome(word *, word *, word *, _Bool) __asm__("outcome$own");
extern word *own_status(word *, word *, _Bool) __asm__("status$own");

extern word *bundle(word *, word *, word, double, _Bool);
extern word bundle_number(word *, word *);
extern word *bundle_first(word *, word *);
extern word *bundle_last(word *, word *);
extern word *bundle_choose(word *, word *);
extern word *pair_child(word *, word *);
extern word *pair_choose(word *, word *);
extern word bundle_x(word *, word *);
extern double bundle_value(word *, word *);

extern _Bool same_event(word *, word *, word *);
extern _Bool has_payload(word *, word *);
extern _Bool same_text(word *, word *, word *);
extern _Bool different_text(word *, word *, word *);

static word bundle_slots[5];
static word dropped, empty_drops;
static word tagged;
static word context[1], objects[7][7], slots[9], owners[7], failures, site;
static word stop, comparisons, strings;
word coil_native_eq(word *ctx, word *a, word *b) {
    if (ctx != context || *ctx || !a || !b) __builtin_trap();
    ++comparisons;
    if (stop) *ctx = 2;
    return a[1] == b[1];
}
word coil_native_str_eq(word *ctx, word *a, word *b) {
    if (ctx != context || *ctx || !a || !b) __builtin_trap();
    ++strings;
    if (stop) *ctx = 2;
    return a[0] == b[0];
}
word *coil_native_alloc(word *ctx, word kind, word data, word count, word extra) {
    if (ctx != context || *ctx) __builtin_trap();
    word type = (unsigned)extra;
    word kinds = extra >> 32;
    if (kind == 2 && type == 0xffffffffUL) {
        word *payload = (word *)data;
        if (count != 5 || kinds != 598 || !payload || payload[0] != (word)objects[0] ||
            payload[1] != 42 || payload[2] != 0xc002000000000000UL || payload[3] != 1 ||
            payload[4] != payload[0]) __builtin_trap();
        if (stop) {
            *ctx = 2;
            return 0;
        }
        for (word i = 0; i < count; ++i) bundle_slots[i] = payload[i];
        owners[0] += 2;
        objects[6][0] = 3;
        objects[6][1] = type;
        objects[6][2] = 1;
        objects[6][3] = (word)bundle_slots;
        objects[6][4] = count;
        return objects[6];
    }
    if (kind == 2) {
        word *payload = (word *)data;
        if (!((type == 0 && !count && !data && !kinds) ||
              (type == 1 && count == 3 && kinds == 21 && data &&
               payload[0] == ~0UL && payload[1] == (1UL << 63) && payload[2] == 1) ||
              (type == 2 && count == 2 && kinds == 6 && data &&
               payload[0] == (word)objects[0] && payload[1] == 42))) __builtin_trap();
        type += 4;
    } else if (kind != 3 || data || !((type == 1 && count == 3 && kinds == 21) ||
          (type == 2 && count == 2 && kinds == 10) ||
          (type == 3 && count == 9 && kinds == 87382))) __builtin_trap();
    if (stop) {
        *ctx = 2;
        return 0;
    }
    word *result = objects[type - 1];
    if (count > 4) result[3] = (word)slots;
    return result;
}
word coil_native_rc(word *ctx, word *object, word action) {
    if (ctx != context || *ctx || action > 1) __builtin_trap();
    if (action) {
        ++dropped;
        if (!object) {
            ++empty_drops;
            return 0;
        }
    }
    // Match Coil's find_object normalization of a tagged Err.
    if ((word)object & 1) {
        ++tagged;
        object = (word *)((word)object ^ 1);
    }
    for (word i = 0; i < 7; ++i) {
        if (object == objects[i]) {
            if (action) {
                if (!owners[i]) __builtin_trap();
                --owners[i];
            } else {
                ++owners[i];
            }
            return 0;
        }
    }
    __builtin_trap();
}
word product_bail(word *ctx, word reason, word location) {
    if (ctx != context || reason) __builtin_trap();
    if (location < 6 && !*ctx) __builtin_trap();
    ++failures;
    site = location;
    return 0;
}
int main(void) {
    word *p = sample(context, ~0UL, -0.0, 1);
    if (p != objects[0] || p[3] != ~0UL || p[4] != 1UL << 63 ||
        p[5] != 1 || owners[0] != 1) return 1;
    word *q = pair(context, p, p);
    if (q != objects[1] || q[3] != (word)p || q[4] != (word)p ||
        owners[0] != 3 || owners[1] != 1) return 2;
    word *r = record(context, p, 42, 0);
    if (r != objects[2] || slots[0] != (word)p || slots[8] != 0 ||
        owners[0] != 4 || owners[2] != 1) return 3;
    for (word i = 1; i < 8; ++i) if (slots[i] != 42) return 4;
    if (empty(context) != objects[3] || owners[3]) return 6;
    if (reading(context, ~0UL, -0.0, 1) != objects[4] || owners[4] != 1) return 7;
    // The allocator owns payload retention. No extra retain of p here.
    if (saved(context, p, 42) != objects[5] || owners[5] != 1 || owners[0] != 4) return 8;
    // A miss must not even inspect storage. This variant has a
    // deliberately inaccessible spill pointer.
    word event[] = {3, 0, 1, 1, 3, 0};
    if (!is_empty(context, event) || reading_value(context, event, 7) != 7 ||
        reading_float(context, event) != -1.0 || failures) return 11;
    event[1] = (1UL << 32) | 1;
    event[2] = 3 << 8;
    event[3] = 84;
    event[4] = 0x4004000000000000UL;
    event[5] = 1;
    if (is_empty(context, event) || reading_value(context, event, 7) != 84 ||
        reading_float(context, event) != 2.5) return 12;
    event[5] = 0;
    if (reading_value(context, event, 7) != 7) return 13;
    word values[] = {42, 0, 1};
    event[2] = 1;
    event[3] = (word)values;
    event[4] = 3;
    if (reading_value(context, event, 7) != 42 || failures) return 14;
    stop = 1;
    if (pair(context, p, p) || failures != 1 || site != 1 ||
        owners[0] != 4 || owners[1] != 1) return 5;
    *context = 0;
    if (saved(context, p, 42) || failures != 2 || site != 5 ||
        owners[0] != 4 || owners[5] != 1) return 9;
    *context = 0;
    if (empty(context) || failures != 3 || site != 3 || owners[3]) return 10;
    *context = 0;
    if (is_empty(context, 0) || failures != 4 || site != 6) return 15;
    event[0] = 2;
    if (reading_value(context, event, 7) || failures != 5 || site != 7) return 16;
    event[0] = 3;
    event[4] = 2;
    if (reading_float(context, event) != 0.0 || failures != 6 || site != 8) return 17;
    word *fallback = objects[2];
    if (saved_value(context, event, fallback) != fallback || owners[2] != 2) return 18;
    event[1] = 2;
    values[0] = (word)p;
    p[0] = 2;
    p[2] = 3 << 8;
    p[3] = 87;
    if (saved_x(context, event) != 87 || owners[0] != 4) return 19;
    if (saved_value(context, event, fallback) != p || owners[0] != 5 ||
        owners[2] != 2 || failures != 6) return 20;
    event[4] = 1;
    if (saved_value(context, event, fallback) || failures != 7 ||
        owners[0] != 5 || owners[2] != 2) return 21;
    if (!optional_empty(context, 0) || optional_empty(context, p)) return 22;
    if (optional_x(context, 0) != ~0UL || optional_x(context, p) != 87) return 23;
    if (maybe_sample(context, p, 0) || owners[0] != 5) return 24;
    if (maybe_sample(context, p, 1) != p || owners[0] != 6) return 25;
    if (optional_value(context, p, fallback) != p || owners[0] != 7 ||
        optional_value(context, 0, fallback) != fallback || owners[2] != 3) return 26;
    word ok = (word)p, err = ok | 1;
    if (result_x(context, ok) != 87 || result_x(context, err) != ~0UL) return 27;
    if (result_error(context, ok, fallback) != fallback || owners[2] != 4 ||
        result_error(context, err, fallback) != p || owners[0] != 8 || failures != 7) return 28;
    if (outcome(context, p, fallback, 1) != ok || owners[0] != 9 || tagged) return 29;
    if (outcome(context, fallback, p, 0) != err || owners[0] != 10 ||
        tagged != 1 || owners[2] != 4) return 30;
    if (status(context, p, 1) || owners[0] != 10) return 31;
    if (status(context, p, 0) != p || owners[0] != 11 || tagged != 1) return 32;
    if (own_option(context, 0, fallback) != fallback || owners[2] != 4 ||
        dropped != 1 || empty_drops != 1) return 33;
    if (own_option(context, p, fallback) != p || owners[2] != 3 || owners[0] != 11) return 34;
    if (own_error(context, ok, fallback) != fallback || owners[0] != 10 ||
        owners[2] != 3) return 35;
    if (own_error(context, err, fallback) != p || owners[2] != 2 || owners[0] != 10) return 36;
    // Aliased arguments carry two owners. Only one survives the call.
    if (own_error(context, err, p) != p || owners[0] != 9 || dropped != 5 ||
        empty_drops != 1 || tagged != 1) return 37;
    if (own_maybe(context, p, 1) != p || owners[0] != 9) return 38;
    if (own_maybe(context, p, 0) || owners[0] != 8) return 39;
    if (own_status(context, p, 0) != p || owners[0] != 8) return 40;
    if (own_status(context, p, 1) || owners[0] != 7) return 41;
    if (own_outcome(context, p, fallback, 1) != ok || owners[0] != 7 ||
        owners[2] != 1) return 42;
    if (own_outcome(context, fallback, p, 0) != err || owners[0] != 7 ||
        owners[2] || tagged != 1) return 43;
    if (own_outcome(context, p, p, 0) != err || owners[0] != 6 ||
        dropped != 10 || empty_drops != 1 || tagged != 1) return 44;
    if (bundle(context, p, 42, -2.25, 1) || failures != 8 || owners[0] != 6 ||
        owners[6]) return 45;
    *context = 0;
    stop = 0;
    word *tuple = bundle(context, p, 42, -2.25, 1);
    if (tuple != objects[6] || owners[6] != 1 || owners[0] != 8 ||
        bundle_number(context, tuple) != 42 || bundle_value(context, tuple) != -2.25) return 46;
    bundle_slots[3] = 3;
    if (bundle_value(context, tuple) != 2.25) return 47;
    // Distinguish the two selectors and check one retain for each.
    bundle_slots[4] = (word)fallback;
    if (bundle_first(context, tuple) != p || owners[0] != 9 ||
        bundle_last(context, tuple) != fallback || owners[2] != 1) return 48;
    // Reading both fields borrows the samples, even if they alias.
    word second[] = {2, 0, 3 << 8, 39, 0, 0};
    bundle_slots[4] = (word)second;
    if (bundle_x(context, tuple) != 126) return 52;
    bundle_slots[4] = (word)p;
    if (bundle_x(context, tuple) != 174 || owners[0] != 9) return 53;
    // A failed check after the early retain in MIR must not leak an owner.
    tuple[4] = 4;
    if (bundle_first(context, tuple) || owners[0] != 9 || failures != 9) return 49;
    tuple[4] = 5;
    tuple[3] = 0;
    if (bundle_last(context, tuple) || failures != 10) return 50;
    tuple[2] = 5 << 8;
    if (bundle_number(context, tuple) || failures != 11) return 51;
    tuple[2] = 1;
    tuple[3] = (word)bundle_slots;
    bundle_slots[4] = 0;
    if (bundle_x(context, tuple) || failures != 12 || owners[0] != 9) return 54;
    word last_site = site;
    bundle_slots[0] = 0;
    bundle_slots[4] = 1; // inaccessible, the first failure must exit
    if (bundle_x(context, tuple) || failures != 13 || site == last_site) return 55;
    // A selector takes one owner and never touches the discarded reference.
    bundle_slots[0] = (word)p;
    bundle_slots[3] = 1;
    bundle_slots[4] = (word)fallback;
    if (bundle_choose(context, tuple) != p || owners[0] != 10 || owners[2] != 1) return 56;
    bundle_slots[3] = 0;
    if (bundle_choose(context, tuple) != fallback || owners[0] != 10 || owners[2] != 2) return 57;
    bundle_slots[4] = (word)p;
    if (bundle_choose(context, tuple) != p || owners[0] != 11 || dropped != 10) return 58;
    tuple[4] = 4;
    if (bundle_choose(context, tuple) || failures != 14 || owners[0] != 11) return 59;
    // The branch must guard the child read. The other handle is inaccessible.
    word children[] = {2, 0, 2 << 8, (word)fallback, (word)p};
    word links[] = {3, 0xffffffffUL, 3 << 8, (word)children, 1, 1};
    if (pair_child(context, links) != p || pair_choose(context, links) != p ||
        owners[0] != 13) return 60;
    links[3] = 1;
    links[4] = 0;
    links[5] = (word)children;
    if (pair_choose(context, links) != fallback || owners[2] != 3) return 61;
    links[5] = 0;
    if (pair_choose(context, links) || failures != 15 || owners[2] != 3 || dropped != 10) return 62;
    word one[] = {7, 0}, two[] = {7, 1}, three[] = {8, 0};
    if (!same_event(context, one, three) || same_event(context, one, two) ||
        has_payload(context, one) || !has_payload(context, two) || comparisons != 4) return 63;
    if (!same_text(context, one, two) || same_text(context, one, three) ||
        different_text(context, one, two) || !different_text(context, one, three) ||
        strings != 4) return 64;
    stop = 1;
    // The failed helper's word must not escape, even through !=.
    if (different_text(context, one, three) || failures != 16 || strings != 5) return 65;
    *context = 0;
    if (same_event(context, one, three) || failures != 17 || comparisons != 5) return 66;
    *context = 0;
    if (has_payload(context, two) || failures != 18 || comparisons != 5) return 67;
    return 0;
}
