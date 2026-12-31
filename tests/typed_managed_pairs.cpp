// Managed pairs keep the platform's C struct layout. Equal handle bits may
// still carry distinct release obligations.
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>

using H = std::int64_t;
struct Words { H first, second; };
struct Number { H owner; double value; };
struct Reversed { double value; H owner; };

extern "C" H managed_oo(H);
extern "C" H managed_oi(H);
extern "C" H managed_io(H);
extern "C" double managed_of(H);
extern "C" double managed_fo(H, Reversed (*)(H));

static constexpr H input = INT64_MIN, integer = 0x7123456789abcdef;
static constexpr double number = -123.25;
static H first, second;
enum Failure { None, Acquire, Inspect };
static Failure fail;
static bool two;
static unsigned calls, drops;

static void acquire(H source) {
    assert(source == input && !calls && !drops);
    ++calls;
    if (fail == Acquire) throw Acquire;
}

extern "C" Words acquire_oo(H h) { acquire(h); return {first, second}; }
extern "C" Words acquire_oi(H h) { acquire(h); return {first, integer}; }
extern "C" Words acquire_io(H h) { acquire(h); return {integer, first}; }
extern "C" Number acquire_of(H h) { acquire(h); return {first, number}; }
extern "C" Reversed acquire_fo(H h) { acquire(h); return {number, first}; }

extern "C" H inspect_pair(H x, H y) {
    assert(calls == 1 && !drops && x == first && y == (two ? second : input));
    ++calls;
    if (fail == Inspect) throw Inspect;
    return integer;
}

extern "C" void drop_managed(H h) noexcept {
    assert(calls == (fail == Acquire ? 1u : 2u));
    assert(std::uncaught_exceptions() == (fail == None ? 0 : 1));
    if (fail == Acquire) {
        // The result never materialized.
        assert(!drops && h == input);
    } else {
        const H order[] = {second, first, input};
        unsigned index = drops + !two;
        assert(index < 3 && h == order[index]);
    }
    ++drops;
}

template<class T>
static void check(T (*invoke)(H), T expected, bool two_owners) {
    two = two_owners;
    for (bool alias : {false, true}) {
        first = alias ? input : INT64_MAX;
        second = alias ? input : -97;
#ifdef NO_CLEANUP
        for (Failure mode : {None}) {
#else
        for (Failure mode : {None, Acquire, None, Inspect, None}) {
#endif
            fail = mode;
            calls = drops = 0;
            try {
                T result = invoke(input);
                assert(mode == None && result == expected);
            } catch (Failure origin) {
                assert(mode != None && origin == mode);
            }
            assert(calls == (mode == Acquire ? 1u : 2u));
            assert(drops == (mode == Acquire ? 1u : two ? 3u : 2u));
            assert(!std::uncaught_exceptions());
        }
    }
}

int main() {
    check(managed_oo, integer, true);
    check(managed_oi, integer, false);
    check(managed_io, integer, false);
    check(managed_of, number, false);
    check(+[](H h) { return managed_fo(h, acquire_fo); }, number, false);
}
