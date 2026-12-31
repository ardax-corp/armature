// Linked once per fixture. A counted slot may already own the source,
// and preparing a pinned row or compacting text may change its identity.
#include <stdint.h>

typedef int64_t H;
enum { VECTOR = 1, SOURCE, COPY, OLD };
static H refs[5], slot, previous, prepared, events;
static int transfer;

#ifdef TEXT_ROWS
extern H write_text(H, H, H);
#else
extern H replace(H, H, H);
#ifdef __APPLE__
extern H take(H, H, H) __asm__("_replace$own");
#else
extern H take(H, H, H) __asm__("replace$own");
#endif
#endif

#ifdef WALK_OWNER
static int generated_frame(uintptr_t pc) {
#ifdef TEXT_ROWS
    return pc == (uintptr_t)write_text;
#else
    return pc == (uintptr_t)(transfer ? take : replace);
#endif
}
#include "walk_owner.h"
#endif

static void record(H event) {
#ifdef WALK_OWNER
    check_stack();
#endif
    events = 10 * events + event;
}

static void drop(H h) {
    if (h < VECTOR || h > OLD || !refs[h]) __builtin_trap();
    --refs[h];
}

#ifdef TEXT_ROWS
H test_retain(H h) {
    if (h != SOURCE || !refs[h]) __builtin_trap();
    record(2);
    ++refs[h];
    return h;
}
#ifndef TRY_KEEP
H test_keep(H h) {
    if (h != SOURCE || refs[h] != 2 + (slot == SOURCE)) __builtin_trap();
    record(3);
    drop(h);
    ++refs[prepared];
    return prepared;
}
#endif
#elif !defined(TRY_SHARE)
H test_share(H h) {
    if (h != SOURCE || !refs[h]) __builtin_trap();
    record(1);
    ++refs[prepared];
    return prepared;
}
#endif

static H prepared_handle(void) {
#if defined(TRY_SHARE) || defined(TRY_KEEP)
    // A nonzero owner need not fit in a signed or unsigned 32-bit word.
    if (prepared == COPY) return INT64_MIN;
#endif
    return prepared;
}

void test_release(H h) {
#ifdef TRY_KEEP
    if (events == 23) {
        // Failed compaction releases the retained input before any length check.
        if (h != SOURCE || refs[h] != 2 + (slot == SOURCE)) __builtin_trap();
        record(6);
        drop(h);
        return;
    }
#endif
    if (h == VECTOR) record(7);
    else if (transfer && events == 1) {
        if (h != SOURCE) __builtin_trap();
        record(8);
    } else {
        if (h != prepared_handle()) __builtin_trap();
        h = prepared;
        record(6);
    }
    drop(h);
}

H test_length(H h) {
    if (h != VECTOR || !refs[h] || !refs[prepared]) __builtin_trap();
    record(4);
    return 1;
}

void test_replace(H h, H i, H value) {
    if (h != VECTOR || !refs[h] || i || value != prepared_handle() || !refs[prepared]) __builtin_trap();
    record(5);
    drop(slot);
    slot = prepared;
}

#ifdef WALK_OWNER
__attribute__((always_inline))
#endif
static inline H run(int mode, int copy, int alias, H i) {
    transfer = mode;
    refs[VECTOR] = 1 + mode;
    refs[SOURCE] = 1;
    refs[COPY] = refs[OLD] = events = 0;
    previous = slot = alias ? SOURCE : OLD;
    ++refs[slot];
    prepared = copy ? COPY : SOURCE;
#ifdef TEXT_ROWS
    return write_text(VECTOR, i, SOURCE);
#else
    return mode ? take(VECTOR, i, SOURCE) : replace(VECTOR, i, SOURCE);
#endif
}

static int balanced(void) {
    drop(slot);
    return refs[VECTOR] == 1 && refs[SOURCE] == !transfer && !refs[COPY] && !refs[OLD];
}

#if defined(BAD_REPLACE) || defined(CHECK_FAILURES)
extern void write_report(const H *);
H report(H reason, H site) {
    if (slot != previous || !balanced()) __builtin_trap();
    H result[] = {events, reason, site};
    write_report(result);
    return 0;
}
#else
H report(H reason, H site) {
    (void)reason;
    (void)site;
    __builtin_trap();
}
#endif

#ifdef BAD_REPLACE
int main(void) {
    run(BAD_REPLACE / 4, (BAD_REPLACE / 2) % 2, BAD_REPLACE % 2, BAD_REPLACE % 2 ? 1 : INT64_MIN);
    return 1;
}
#else
#ifdef CHECK_FAILURES
static int successes(void) {
#else
int main(void) {
#endif
#ifdef TEXT_ROWS
    const int modes = 1;
#else
    const int modes = 2;
#endif
    for (int mode = 0; mode < modes; ++mode)
        for (int copy = 0; copy < 2; ++copy)
            for (int alias = 0; alias < 2; ++alias) {
                if (run(mode, copy, alias, 0) || slot != prepared || !balanced()) return 1;
#ifdef TEXT_ROWS
                if (events != 2345) return 2;
#else
                if (events != (mode ? 18457 : 145)) return 2;
#endif
            }
    return 0;
}
#endif
