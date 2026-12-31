#include "typed.h"
#include <cassert>
#include <cstdint>
#include <exception>
#include <unwind.h>

using Word = std::int64_t;
using Entry = Word (*)(Word, Word, Word, Word);
static constexpr Word add_site = 0x100000001LL, bounds_site = add_site + 1;
static Word program[] = {
    ARM_GUARD_CLEANUP_HEADER(2, 4, 4),
    ARM_OWNER, 4, ARM_OWNER, ARM_OWNER, ARM_I64, ARM_I64,
    ARM_TRY_OWNER, 4, ARM_ON_SUCCESS, ARM_OWNER, ARM_I64, ARM_I64,
    ARM_OWNER, 1, ARM_BORROW,
    ARM_TRY_OWNER, 2, ARM_ON_SUCCESS, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    ARM_I64, 2, ARM_I64, ARM_I64,

    // Outer keeps the original on refusal or unwind, transfers the temporary.
    2, 1, ARM_CALL, 1, 4, 0, 1, 2, 3, ARM_CHECK_OWNER, 1, 1, 4, 1, 1, 0,
    1, ARM_OWNER, 0, ARM_RETURN, 0,

    // Inner owns both child and temporary at the first guard, only child
    // at the second. Neither guard may release the conditional input.
    3, 5, ARM_CALL, 2, 1, 1,
          ARM_CHECKED, ARM_ADD, 2, 3, add_site, 5,
          ARM_CALL, 4, 1, 1,
          ARM_CHECKED, ARM_BOUNDS, 5, 3, bounds_site, 5,
          ARM_CALL, 3, 2, 0, 7, ARM_CHECK_OWNER, 1, 2, 8, 4, 2, 2, 0, 4,
    2, ARM_OWNER, ARM_OWNER, 1, ARM_CALL, 4, 1, 1, ARM_RETURN, 0,
    2, ARM_ON_SUCCESS, ARM_OWNER, 1, ARM_CALL, 4, 1, 1, ARM_RETURN_FAILURE,
};

extern "C" Word *guard_words() {
    program[3] |= ARM_FEATURE_TRY_OWNER | ARM_FEATURE_FAILURE | ARM_FEATURE_BOUNDS;
    return program;
}
extern "C" Word guard_count() { return sizeof(program) / sizeof(Word); }

struct Failure { Word reason, site; };
static constexpr Word original = INT64_MIN + 1, temporary = INT64_MAX, child = 0x100000005LL;
static const char *events;
static Word replacement;
static void event(char code) {
    assert(*events == code);
    ++events;
}

static Word acquire(Word owner) {
    assert(owner == temporary);
    event('+');
    return child;
}

static Word attempt(Word owner, Word index) {
    assert(owner == original && index == 5);
    event('?');
    return replacement;
}

static void drop(Word owner) noexcept {
    assert(owner == temporary || owner == child || owner == original);
    assert(std::uncaught_exceptions() == (owner == original ? 1 : 0));
    event(owner == temporary ? 't' : owner == child ? 'c' : 'o');
}

static Word report(Word reason, Word site) {
    event('!');
    throw Failure{reason, site};
}

extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int, _Unwind_Action, _Unwind_Exception_Class, _Unwind_Exception *, _Unwind_Context *);

extern "C" Word guard_import(Word index) {
    switch (index) {
    case 2: return (intptr_t)acquire;
    case 3: return (intptr_t)attempt;
    case 4: return (intptr_t)drop;
    case 5: return (intptr_t)report;
    case 6: return (intptr_t)__gcc_personality_v0;
    case 7: return (intptr_t)_Unwind_Resume;
    default: return 0;
    }
}

static void normal(Entry entry, Word result) {
    events = "+t?c";
    replacement = result;
    assert(entry(original, temporary, -2, 7) == (result ? result : original));
    assert(!*events);
}

static void failure(Entry entry, Word a, Word b, Word reason, Word site, const char *order) {
    events = order;
    try {
        entry(original, temporary, a, b);
        assert(false && "guard returned after failure");
    } catch (const Failure &error) {
        assert(error.reason == reason && error.site == site && !*events);
    }
}

extern "C" Word guard_run(Word address) noexcept {
    try {
        auto entry = (Entry)(intptr_t)address;
        normal(entry, 77);
        failure(entry, INT64_MAX, 1, 1, add_site, "+ct!o");
        normal(entry, 0);
        failure(entry, 0, 7, 5, bounds_site, "+tc!o");
        failure(entry, -8, 7, 5, bounds_site, "+tc!o");
        normal(entry, original);
        return 1;
    } catch (...) {
        return 0;
    }
}
