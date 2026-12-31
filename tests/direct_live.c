#include <stdint.h>
#ifdef PRINT_LIVE
#include <inttypes.h>
#include <stdio.h>
#endif

typedef int64_t H;
#define ROWS INT64_MIN
#define ROW INT64_MAX
#define COPY (INT64_MIN + 17)
extern H live_at(H, H, H);
extern H live_twice(H, H, H);
extern H live_join(_Bool, H, H);

#ifdef WALK_OWNER
#ifdef NESTED_LIVE
extern H increment(H);
extern H flip(H);
static int helper_frames;
#endif
static int generated_frame(uintptr_t pc) {
#ifdef NESTED_LIVE
    if (pc == (uintptr_t)increment) {
        if (helper_frames != 2) __builtin_trap();
        --helper_frames;
    } else if (pc == (uintptr_t)flip) {
        if (helper_frames != 1) __builtin_trap();
        --helper_frames;
    }
#endif
    return pc == (uintptr_t)live_at || pc == (uintptr_t)live_twice || pc == (uintptr_t)live_join;
}
#include "walk_owner.h"
#endif

// A share can return the original token or an independent copy. The joined
// row is retained directly, with no share or intermediate release.
static H events, owners, row, shared, current;
static H outer_length = 2;
#if defined(MULTI_LIVE) || defined(BRANCH_LIVE)
// Both variants use indices zero and three.
static const H last = 3;
#else
static const H last = 1;
#endif

H test_length(H h) {
    if (h == ROWS) {
        if (events || owners) __builtin_trap();
        events = 1;
        return outer_length;
    }
    if (h != current || owners != 1 || (events != 123 && events != 12345)) __builtin_trap();
    events = events * 10 + 6;
    return last + 1;
}

H test_borrow(H h, H i) {
    if (h != ROWS || events != 1 || (uint64_t)i >= (uint64_t)outer_length) __builtin_trap();
    events = 12;
    row = i;
    return ROW;
}

H test_retain(H h) {
    if (h != ROW || events != 12 || owners) __builtin_trap();
    events = 123;
    owners = 1;
    return current = h;
}

H test_share(H h) {
    if (h != ROW || events != 123 || owners != 1) __builtin_trap();
    events = 1234;
    owners = 2;
    return current = shared;
}

H test_read(H h, H i) {
    if (h != current || owners != 1 || (i != 0 && i != last) ||
        (events != 1236 && events != 123456)) __builtin_trap();
    events = events * 10 + 7;
    return row ? (i ? 9 : 5) : (i ? 42 : -7);
}

void test_release(H h) {
#ifdef WALK_OWNER
    check_stack();
#endif
#ifdef CHECKED_LIVE
    // Overflow is detected before the row length check.
    if (owners == 1 && h == current && (events == 123 || events == 12345)) {
        events = events * 10 + 8;
        --owners;
        return;
    }
#endif
    if (owners == 2 && events == 1234 && h == ROW) events = 12345;
    else if (owners == 1 && h == current &&
             (events == 1236 || events == 12367 || events == 123456 || events == 1234567))
        events = events * 10 + 8;
    else __builtin_trap();
    --owners;
}

#ifdef BAD_LIVE
extern void write_report(const H *);
H report(H reason, H site) {
#if defined(WALK_OWNER) && defined(CHECKED_LIVE) && BAD_LIVE >= 9
#ifdef NESTED_LIVE
    // Addition fails inside increment, multiplication in its caller flip.
    helper_frames = site == 2 ? 2 : 1;
#endif
    check_stack();
#ifdef NESTED_LIVE
    if (helper_frames) __builtin_trap();
#endif
#endif
    if (owners) __builtin_trap();
    H result[] = {events, reason, site};
    write_report(result);
    return 0;
}

int main(void) {
    shared = BAD_LIVE % 2 ? COPY : ROW;
    if (BAD_LIVE == 0) live_at(ROWS, -1, 0);
    if (BAD_LIVE == 1) live_at(ROWS, 0, INT64_MIN / 3);
    if (BAD_LIVE == 2) live_at(ROWS, 1, 3);
    if (BAD_LIVE == 3) live_twice(ROWS, 0, 2);
    if (BAD_LIVE == 4) live_twice(ROWS, 1, -3);
    if (BAD_LIVE == 5) live_join(1, ROWS, 3);
    if (BAD_LIVE == 6) live_join(0, ROWS, INT64_MAX / 3 - 1);
    if (BAD_LIVE == 7 || BAD_LIVE == 8) {
        outer_length = BAD_LIVE - 7;
        live_join(BAD_LIVE == 7, ROWS, 0);
    }
#ifdef CHECKED_LIVE
    if (BAD_LIVE == 9) live_at(ROWS, 1, INT64_MAX);
    if (BAD_LIVE == 10) live_twice(ROWS, 0, INT64_MAX);
#ifdef BRANCH_LIVE
    // Negation produces INT64_MAX, so the next call fails on addition.
    if (BAD_LIVE == 11) live_twice(ROWS, 1, -INT64_MAX);
    if (BAD_LIVE == 14) live_at(ROWS, 0, INT64_MIN);
    if (BAD_LIVE == 15) live_twice(ROWS, 1, INT64_MIN);
    if (BAD_LIVE == 16) live_join(1, ROWS, INT64_MIN);
    if (BAD_LIVE == 17) live_join(0, ROWS, INT64_MIN);
#elif defined(MULTI_LIVE)
    // First flip returns INT64_MAX - 1. Only the second multiply fails.
    if (BAD_LIVE == 11) live_twice(ROWS, 1, INT64_MAX / 3 - 1);
    if (BAD_LIVE == 14) live_at(ROWS, 0, INT64_MIN);
    if (BAD_LIVE == 15) live_twice(ROWS, 1, INT64_MAX / 3);
    if (BAD_LIVE == 16) live_join(1, ROWS, INT64_MAX / 3);
    if (BAD_LIVE == 17) live_join(0, ROWS, INT64_MIN / 3 - 2);
#else
    if (BAD_LIVE == 11) live_twice(ROWS, 1, INT64_MAX - 1);
#endif
    if (BAD_LIVE == 12) live_join(0, ROWS, INT64_MAX);
    if (BAD_LIVE == 13) live_join(1, ROWS, INT64_MAX);
#endif
    return 1;
}
#else
H report(H reason, H site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}

static int done(H expected) {
    int ok = !owners && events == expected;
    events = 0;
    return ok;
}

int main(void) {
#if defined(BRANCH_LIVE)
    // -3 maps to 3. The unselected (-3 + 1) - INT64_MAX would overflow.
    // Each double call takes both branches in the opposite order.
    const H start = -3, once = INT64_MAX - 1, twice = -INT64_MAX + 1;
    const H second = INT64_MAX - 4, expected = -7;
#elif defined(MULTI_LIVE)
    const H start = 0, once = -1, twice = -1, second = -1, expected = 42;
#elif defined(CHECKED_LIVE)
    const H start = 0, once = -1, twice = -2, second = -1, expected = -7;
#else
    const H start = 0, once = 1, twice = 0, second = 1, expected = -7;
#endif
    for (int copy = 0; copy != 2; ++copy) {
        shared = copy ? COPY : ROW;
        H a = live_at(ROWS, 0, start);
        if (a != 42 || !done(12345678)) return 1;
        H b = live_twice(ROWS, 0, twice);
        if (b != expected || !done(12345678)) return 2;
        H c = live_join(0, ROWS, start);
        if (c != 9 || !done(123678)) return 3;
#ifdef PRINT_LIVE
        if (!copy) printf("%" PRId64 "\n%" PRId64 "\n%" PRId64 "\n", a, b, c);
#endif
        if (live_at(ROWS, 1, once) != 5 || !done(12345678)) return 4;
        if (live_twice(ROWS, 1, second) != 9 || !done(12345678)) return 5;
        if (live_join(1, ROWS, once) != -7 || !done(123678)) return 6;
    }
    return 0;
}
#endif
