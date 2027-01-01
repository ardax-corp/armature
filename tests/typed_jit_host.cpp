#include "typed.h"
#include <cassert>
#include <cstdint>
#include <cstdarg>
#include <cstring>
#include <exception>
#include <initializer_list>
#include <unwind.h>

extern "C" _Unwind_Reason_Code __gcc_personality_v0(
    int, _Unwind_Action, _Unwind_Exception_Class, _Unwind_Exception *, _Unwind_Context *);

using Word = std::int64_t;

// Outer owns the parent throughout. It lends it to make_child, then
// transfers the new child unconditionally to the generated inner function.
static constexpr Word program[] = {
    0x41524d54, 1, 32, ARM_FEATURE_BORROW_PAIRS | ARM_FEATURE_PAIR_TRANSFERS | ARM_FEATURE_MANAGED_PAIRS |
        ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_VARIADIC | ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES |
        ARM_FEATURE_CLEANUP | ARM_FEATURE_PROJECTIONS | ARM_FEATURE_LOCAL_PROJECTIONS,
    0, 3, 4, 5,
    ARM_I64, 3, ARM_OWNER, ARM_I64, ARM_I64, // outer
    ARM_I64, 3, ARM_OWNER, ARM_I64, ARM_I64, // inner
    ARM_BORROW, 1, ARM_BORROW,         // view
    ARM_OWNER, 2, ARM_BORROW, ARM_I64, // make_child
    ARM_I64, 1, ARM_PAIR(ARM_BORROW, ARM_I64), // inspect
    ARM_VOID, 1, ARM_OWNER,            // release
    ARM_I64, 1, ARM_I64,              // combine(input, ...)
    1, 5,
    ARM_CONST, ARM_I64, 0, ARM_ADD, 1, 3, // removable without affecting the source keys
    ARM_CALL, 3, 2, 0, 4,
    ARM_CALL, 1, 3, 5, 4, 2,
    ARM_CALL, 5, 1, 0,
    ARM_RETURN, 6,
    // The view is borrowed, even on throw. Only inner owns the child.
    1, 5,
    ARM_CALL, 2, 1, 0,
    ARM_MAKE_PAIR, 3, 1,
    ARM_CALL, 4, 1, 4,
    ARM_VARIADIC, -1, 6, 2, 1, 5,
    ARM_CALL, 5, 1, 0,
    ARM_RETURN, 6,
    1, 0, ARM_RETURN, 0,
};
static_assert(program[44] == ARM_CALL && program[49] == ARM_CALL && program[55] == ARM_CALL);
static_assert(program[63] == ARM_CALL && program[70] == ARM_CALL && program[58] == 0);
static_assert(program[74] == ARM_VARIADIC && program[80] == ARM_CALL);

extern "C" Word typed_count() { return sizeof(program) / sizeof(Word); }
extern "C" const Word *typed_words(Word mode) {
    if (!mode) return program;
    static Word variant[sizeof(program) / sizeof(Word)];
    std::memcpy(variant, program, sizeof(program));
    if (mode == 1) variant[58] = 5; // release the child again after moving it into inner
    if (mode == 2) variant[75] = 2; // call through inner's pointer parameter
    return variant;
}

struct Handle { Word value; };
struct Failure { int site; Word value; };
static Handle *parent, *child;
static int throwing, calls, drops;

static Word make_child(Word owner, Word input) {
    assert(owner == (intptr_t)parent && !child && !calls && !drops);
    ++calls;
    if (throwing == 1) throw Failure{1, input};
    child = new Handle{parent->value + input};
    return (intptr_t)child;
}

struct View { Word owner, input; };
static Word inspect(View view) {
    const auto [owner, input] = view;
    assert(child && owner == (intptr_t)child && calls == 1 && !drops);
    ++calls;
    if (throwing == 2) throw Failure{2, input};
    return child->value + input;
}

static Word combine(Word input, ...) {
    assert(child && calls == 2 && !drops);
    va_list args;
    va_start(args, input);
    Word value = va_arg(args, Word);
    va_end(args);
    assert(value == child->value + input);
    ++calls;
    if (throwing == 3) throw Failure{3, input};
    return value ^ input;
}

static void release(Word owner) noexcept {
    assert(std::uncaught_exceptions() == (throwing ? 1 : 0));
    if (child) {
        assert(!drops && calls == (throwing == 2 ? 2 : 3) && owner == (intptr_t)child);
        delete child;
        child = nullptr;
    } else {
        assert(parent && owner == (intptr_t)parent && drops == (throwing == 1 ? 0 : 1));
        delete parent;
        parent = nullptr;
    }
    ++drops;
}

extern "C" Word typed_make() { return (intptr_t)make_child; }
extern "C" Word typed_inspect() { return (intptr_t)inspect; }
extern "C" Word typed_combine() { return (intptr_t)combine; }
extern "C" Word typed_release() { return (intptr_t)release; }
extern "C" Word typed_personality() { return (intptr_t)__gcc_personality_v0; }
extern "C" Word typed_resume() { return (intptr_t)_Unwind_Resume; }

// Keep the catch boundary inside C++. Exceptions never cross the Coil
// callback which borrows this entry from the live JIT mapping.
extern "C" Word typed_run(Word address) noexcept {
    using Entry = Word (*)(Word, Word, Word);
    const auto entry = (Entry)(intptr_t)address;
    for (int site : {0, 1, 2, 3, 0}) {
        throwing = site;
        calls = drops = 0;
        const Word input = 0x100000001LL + site;
        parent = new Handle{37};
        try {
            Word result = entry((intptr_t)parent, input, typed_combine());
            assert(!site && result == ((37 + 2 * input) ^ input));
        } catch (const Failure &failure) {
            assert(site && failure.site == site && failure.value == input);
        } catch (...) {
            return 0;
        }
        assert(!parent && !child && drops == (site == 1 ? 1 : 2) && calls == (site ? site : 3));
    }
    return 1;
}
