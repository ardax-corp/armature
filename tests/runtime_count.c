// GNU ld wraps the undefined reference in Armature's object. Calls
// inside the toolkit object already have a definition and bypass this.
#include <stdio.h>
#include <stdlib.h>

long unexpected_panic(long ctx, long reason, long site) { abort(); }
long unexpected_cleanup(long ctx, long *words, long count) { abort(); }

static unsigned unique, pushes, replacements, detachments;
extern long __real_coil_native_set_field(long, long, long, long);
long __wrap_coil_native_set_field(long ctx, long object, long slot, long value) {
    if (!ctx || !object || slot || !value) abort();
    ++replacements;
    return __real_coil_native_set_field(ctx, object, slot, value);
}

extern long __real_coil_native_cow_index(long, long, long);
long __wrap_coil_native_cow_index(long ctx, long array, long index) {
    if (!ctx || !array || index) abort();
    ++detachments;
    return __real_coil_native_cow_index(ctx, array, index);
}

extern long __real_coil_native_cow_field(long, long, long);
long __wrap_coil_native_cow_field(long ctx, long object, long slot) {
    if (!ctx || !object || (slot < 0 || slot > 2)) abort();
    ++unique;
    return __real_coil_native_cow_field(ctx, object, slot);
}

extern long __real_coil_native_array_push(long, long, long);
long __wrap_coil_native_array_push(long ctx, long array, long value) {
    if (!ctx || !array) abort();
    ++pushes;
    return __real_coil_native_array_push(ctx, array, value);
}

static unsigned keeps, copies, reserves, fills, extends;
extern long __real_coil_native_host(long, long, long, const long *, long);
long __wrap_coil_native_host(long ctx, long id, long layout, const long *args, long count) {
    if (id == 174) {
        if (!ctx || layout || count != 4 || !args[0] || !args[1] ||
            args[0] == args[1] || args[2] != (extends != 0) || args[3] != 3 + args[2]) abort();
        ++extends;
        return __real_coil_native_host(ctx, id, layout, args, count);
    }
    if (id == 175) {
        if (!ctx || layout || count != 3 || !args[0] || !args[1] || args[2] != 5) abort();
        ++fills;
        return __real_coil_native_host(ctx, id, layout, args, count);
    }
    if (id == 113) {
        if (!ctx || layout || count != 2 || !args[0] || (args[1] < 3 || args[1] > 5)) abort();
        ++reserves;
        return __real_coil_native_host(ctx, id, layout, args, count);
    }
    if (!ctx || id != 245 || layout || count != 1 || !args[0]) abort();
    ++keeps;
    long result = __real_coil_native_host(ctx, id, layout, args, count);
    if (result != args[0]) ++copies;
    return result;
}

static unsigned views, singles;
extern long __real_coil_native_view(long, long, long *);
long __wrap_coil_native_view(long handle, long store, long *out) {
    if (!handle || store || !out) abort();
    long state = __real_coil_native_view(handle, store, out);
    if (state == 1) ++views;
    else if (state == -3) ++singles;
    else abort();
    if (!out[0] || out[1] != (state == -3 && singles == 1 ? 4 : 7)) abort();
    return state;
}

static unsigned allocations, lengths, reads, writes, retains, releases;

extern long __real_coil_native_store_index(long, long, long, long);
long __wrap_coil_native_store_index(long ctx, long handle, long i, long value) {
    if (!ctx || !handle || i < 0 || i > 1) abort();
    ++writes;
    return __real_coil_native_store_index(ctx, handle, i, value);
}

extern long __real_coil_native_len(long);
extern long __real_coil_native_index(long, long, long);
long __wrap_coil_native_index(long ctx, long handle, long i) {
    if (!ctx || !handle || i < 0 || i >= __real_coil_native_len(handle)) abort();
    ++reads;
    return __real_coil_native_index(ctx, handle, i);
}

long __wrap_coil_native_len(long handle) {
    if (!handle) abort();
    ++lengths;
    return __real_coil_native_len(handle);
}

extern long __real_coil_native_alloc(long, long, long, long, long);
long __wrap_coil_native_alloc(long ctx, long kind, long words, long n, long storage) {
    if (!ctx) abort();
    if (kind == 8) {
        if (storage || (n == 0 ? words != 0 : (!words || n != 4))) abort();
    } else if (kind == 2) {
        if (!((!n && !words && !storage) ||
              (n == 3 && words && storage == (21L << 32 | 1)) ||
              (n == 2 && words && storage == (6L << 32 | 2)) ||
              (n == 5 && words && storage == (598L << 32 | 0xffffffffL) &&
               ((long *)words)[0] == ((long *)words)[4]))) abort();
    } else if (kind == 3) {
        unsigned long kinds = (unsigned long)storage >> 32;
        if (words || !((n == 4 && kinds == 86) || (n == 3 && kinds == 21) || (n == 2 && kinds == 10) ||
                       (n == 3 && (kinds == 41 || kinds == 42)) || (n == 5 && kinds == 614) ||
                       (n == 9 && kinds == 87382))) abort();
    } else {
        if (kind != 0 || (n == 0 ? words != 0 : (!words || (n != 2 && n != 3)))) abort();
        if (storage != 1 && storage != 3 && !((storage == 2 || storage == 5) && !n)) abort();
    }
    ++allocations;
    return __real_coil_native_alloc(ctx, kind, words, n, storage);
}

static unsigned lanes, appends, stores, conversions;
extern long __real_coil_native_lanes_to_words(long, long, long, long, long);
long __wrap_coil_native_lanes_to_words(long ctx, long row, long tags, long payload, long units) {
    if (!ctx || !row || tags || units || (payload != 0 && payload != 2)) abort();
    ++conversions;
    return __real_coil_native_lanes_to_words(ctx, row, tags, payload, units);
}

extern long __real_coil_native_lane_push(long, long, long, long, long, long, long);
long __wrap_coil_native_lane_push(long ctx, long handle, long x, long y, long t, long p, long u) {
    if (!ctx || !handle || t || u) abort();
    if (p == 2) {
        if ((y != 0 && y != 1) || (!y && x)) abort();
    } else if (p || (y != -5 && x != y && (x < 0 || x >= y || y > 17))) abort();
    ++appends;
    return __real_coil_native_lane_push(ctx, handle, x, y, t, p, u);
}

extern long __real_coil_native_lane_store(long, long, long, long, long, long, long, long);
long __wrap_coil_native_lane_store(long ctx, long handle, long i, long x, long y, long t, long p, long u) {
    if (!ctx || !handle || i || t || u || (p == 2 ? (y != 1 && (x || y)) : (p || x != y))) abort();
    ++stores;
    return __real_coil_native_lane_store(ctx, handle, i, x, y, t, p, u);
}

extern long __real_coil_native_lane_index(long, long, long);
long __wrap_coil_native_lane_index(long ctx, long handle, long index) {
    if (!ctx || !handle || index < 0 || index >= __real_coil_native_len(handle)) abort();
    ++lanes;
    return __real_coil_native_lane_index(ctx, handle, index);
}

static unsigned structural, strings;
extern long __real_coil_native_eq(long, long, long);
extern long __real_coil_native_str_eq(long, long, long);
long __wrap_coil_native_eq(long ctx, long a, long b) {
    if (!ctx || !a || !b) abort();
    ++structural;
    return __real_coil_native_eq(ctx, a, b);
}
long __wrap_coil_native_str_eq(long ctx, long a, long b) {
    if (!ctx || !a || !b) abort();
    ++strings;
    return __real_coil_native_str_eq(ctx, a, b);
}

static unsigned empty_releases, zero_retains;
extern long __real_coil_native_rc(long ctx, long word, long how);

long __wrap_coil_native_rc(long ctx, long word, long how) {
    if (!ctx || (how != 0 && how != 1)) abort();
    if (!word && how == 1) ++empty_releases;
    if (!word && how == 0) ++zero_retains;
    if (how == 0) ++retains;
    else ++releases;
    return __real_coil_native_rc(ctx, word, how);
}

__attribute__((destructor)) static void report(void) {
    fprintf(stderr, "Armature allocations %u lengths %u reads %u writes %u retains %u "
            "releases %u empty %u zero_retains %u keeps %u copies %u views %u singles %u unique %u pushes %u "
            "replacements %u detachments %u structural %u strings %u lanes %u appends %u stores %u reserves %u fills %u extends %u conversions %u\n",
            allocations, lengths, reads, writes, retains, releases, empty_releases, zero_retains, keeps, copies,
            views, singles, unique, pushes, replacements, detachments, structural, strings, lanes, appends, stores, reserves, fills, extends, conversions);
}
