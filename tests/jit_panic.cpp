// Share one ownership contract between the typed JIT and ELF fixtures.
#include "typed.h"
#include <cstdint>

using Word = std::int64_t;
#ifndef PANIC_AOT
static constexpr Word program[] = {
    ARM_CLEANUP_HEADER(1, 4, 4),
    ARM_I64, 3, ARM_I64, ARM_OWNER, ARM_I64,
    ARM_OWNER, 3, ARM_I64, ARM_BORROW, ARM_I64,
    ARM_VOID, 3, ARM_I64, ARM_BORROW, ARM_I64,
    ARM_I64, 2, ARM_I64, ARM_BORROW,
    ARM_VOID, 1, ARM_OWNER,
    // ID 0 is the runtime pointer. The first call protects only the
    // incoming owner. Later calls also protect the new handle, ID 3.
    1, 5, ARM_CALL, 1, 3, 0, 1, 2,
          ARM_CALL, 2, 3, 0, 3, 2,
          ARM_CALL, 3, 2, 0, 1,
          ARM_CALL, 4, 1, 3, ARM_CALL, 4, 1, 1, ARM_RETURN, 5,
};

extern "C" const Word *panic_words() { return program; }
extern "C" Word panic_count() { return sizeof(program) / sizeof(Word); }
extern "C" const char *panic_symbols() {
    return "guarded_history,checked_retain,checked_write,checked_read,release_history";
}
#endif

#ifndef PANIC_EMIT
#include "panic_values.h"
#include "coil_panic.hpp"
#include <cassert>
#include <exception>
#include <initializer_list>
#include <unwind.h>

using armature::coil::checked;
using armature::coil::runtime_panic;
using Entry = Word (*)(coil_runtime *, coil_handle, Word);

static coil_handle original;
static unsigned releases, expected;
static bool failing;

extern "C" void release_history(coil_handle h) noexcept {
    assert(std::uncaught_exceptions() == (failing ? 1 : 0));
    assert(h && releases < expected);
    ++releases;
    assert((h == original) == (releases == expected));
    assert(coil_handle_release(h));
}

static void invoke(Entry entry, coil_runtime *rt, coil_handle owner, Word x, bool blocked) {
    original = owner;
    releases = 0;
    expected = blocked || x == -1 ? 1 : 2;
    failing = blocked || x < 0;
    try {
        Word result = entry(rt, owner, x);
        assert(!failing && result == x && !coil_runtime_panicked(rt));
    } catch (const runtime_panic &error) {
        assert(failing && error.runtime == rt && coil_runtime_panicked(rt));
    }
    assert(releases == expected && !std::uncaught_exceptions());
}

static int exercise(Entry entry) {
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    coil_stats stats{}, warm{};
    Word destroyed = 0;
    for (Word x : {Word{0}, Word{-1}, Word{41}, Word{-2}, Word{0}, Word{-3}, Word{0x100000007}}) {
        coil_handle owner = panic_history();
        assert(owner && !coil_runtime_panicked(rt));
        // Reserve a second owner before the panic blocks new exports.
        coil_handle pending = x == -1 ? panic_history() : 0;
        assert(x != -1 || pending);
        invoke(entry, rt, owner, x, false);
        ++destroyed;
        if (x < 0) {
            if (pending) {
                invoke(entry, rt, pending, 17, true);
                ++destroyed;
            }
            // Generated cleanup has returned every handle, but Coil can
            // defer object destruction until the host clears the panic.
            coil_runtime_stats(rt, &stats);
            assert(!stats.handles && coil_runtime_panicked(rt));
            coil_runtime_clear_panic(rt);
        }
        assert(coil_runtime_collect(rt));
        assert(!coil_runtime_panicked(rt) && panic_destroyed() == destroyed);
        coil_runtime_stats(rt, &stats);
        assert(!stats.handles);
        if (destroyed == 1) warm = stats;
        assert(stats.live_objects <= warm.live_objects && stats.heap_bytes <= warm.heap_bytes);
    }
    coil_runtime_free(rt);
    return 1;
}

#ifdef PANIC_AOT
extern "C" Word guarded_history(coil_runtime *, coil_handle, Word);
extern "C" coil_handle checked_retain(coil_runtime *rt, coil_handle h, Word x) {
    return checked<panic_retain>(rt, h, x);
}
extern "C" void checked_write(coil_runtime *rt, coil_handle h, Word x) {
    checked<panic_write>(rt, h, x);
}
extern "C" Word checked_read(coil_runtime *rt, coil_handle h) {
    return checked<panic_read>(rt, h);
}
int main() { return exercise(guarded_history) == 1 ? 0 : 1; }
#else
extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int, _Unwind_Action, _Unwind_Exception_Class, _Unwind_Exception *, _Unwind_Context *);

extern "C" Word panic_import(Word index) {
    switch (index) {
    case 1: return (intptr_t)checked<panic_retain>;
    case 2: return (intptr_t)checked<panic_write>;
    case 3: return (intptr_t)checked<panic_read>;
    case 4: return (intptr_t)release_history;
    case 5: return (intptr_t)__gcc_personality_v0;
    case 6: return (intptr_t)_Unwind_Resume;
    default: return 0;
    }
}

// Never propagate a C++ exception across the Coil callback boundary.
extern "C" Word panic_run(Word address) noexcept {
    try {
        return exercise((Entry)(intptr_t)address);
    } catch (...) {
        return 0;
    }
}
#endif
#endif
