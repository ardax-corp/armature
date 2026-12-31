#include <cassert>
#include <cstdint>
#include <exception>

using Word = std::int64_t;
using Guard = Word (*)(Word, Word, Word, Word, Word);
extern "C" Word guard_add(Word, Word, Word, Word, Word);
extern "C" Word guard_bounds(Word, Word, Word, Word, Word);
extern "C" Word guard_power(Word, Word, Word, Word, Word);
extern "C" Word guard_chain(Word, Word, Word, Word, Word);

static constexpr Word a = INT64_MIN + 1, borrowed = 19, b = INT64_MAX, c = 0x100000005LL;
static constexpr Word add_site = 0x100000001LL, bounds_site = add_site + 1, power_site = add_site + 2;
struct Failure { Word reason, site; };
struct ObserverFailure {};
static bool throw_observer;
static const char *events;
static void event(char code) {
    assert(*events == code);
    ++events;
}

extern "C" Word acquire_ref(Word owner) {
    event('+');
    assert(owner == a);
    return c;
}

extern "C" Word observe_refs(Word first, Word view, Word second, Word child, Word value) {
    event('?');
    assert(first == a && view == borrowed && second == b && child == c);
    if (throw_observer) throw ObserverFailure{};
    return value;
}

extern "C" void release_ref(Word owner) noexcept {
    // The guard path must release before the reporter starts unwinding.
    // An ordinary observer exception must release during unwinding.
    assert(std::uncaught_exceptions() == static_cast<int>(throw_observer));
    assert(owner == a || owner == b || owner == c);
    event(owner == a ? 'a' : owner == b ? 'b' : 'c');
}

extern "C" Word report_guard(Word reason, Word site) {
    event('!');
    throw Failure{reason, site};
}

static void success(Guard fn, Word x, Word y, Word expected, const char *order = "+?abc") {
    events = order;
    assert(fn(a, borrowed, b, x, y) == expected);
    assert(!*events);
}

static void failure(Guard fn, Word x, Word y, Word reason, Word site, const char *order = "+cba!") {
    events = order;
    try {
        fn(a, borrowed, b, x, y);
        assert(false && "guard returned after failure");
    } catch (const Failure &error) {
        assert(error.reason == reason && error.site == site);
        assert(!*events);
    }
}

int main() {
    success(guard_add, -9, 4, -5);
    failure(guard_add, INT64_MAX, 1, 1, add_site);
    failure(guard_add, INT64_MIN, -1, 1, add_site);

    success(guard_bounds, 7, 8, 7);
    success(guard_bounds, -2, -1, -2); // unsigned index comparison
    failure(guard_bounds, 8, 8, 5, bounds_site);
    failure(guard_bounds, -1, 8, 5, bounds_site);

    success(guard_power, -3, 5, -243);
    success(guard_power, INT64_MAX, 0, 1);
    success(guard_power, INT64_MIN, 1, INT64_MIN);
    failure(guard_power, 2, -3, 3, power_site);
    failure(guard_power, 2, 63, 1, power_site);        // final accumulator multiply
    failure(guard_power, 3037000500, 2, 1, power_site); // factor square

    success(guard_chain, -1, 4, 81, "b+ac");
    failure(guard_chain, INT64_MAX, 1, 1, 401, "ba!");
    failure(guard_chain, 0, 4, 5, 402, "ba!");
    failure(guard_chain, -1, 64, 1, 403, "b+ca!");

    // A successful check must retain unwind coverage for the next call.
    throw_observer = true;
    events = "+?cba";
    try {
        guard_power(a, borrowed, b, 2, 10);
        assert(false && "observer exception lost");
    } catch (const ObserverFailure &) {
        assert(!*events);
    }
}
