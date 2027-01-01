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
extern "C" H managed_ob(H);
extern "C" H managed_io(H);
extern "C" double managed_of(H);
extern "C" double managed_fo(H, Reversed (*)(H));
extern "C" Words transfer_outer(H, Words);
extern "C" Words transfer_inner(Words);
extern "C" Reversed transfer_mixed(Number, Reversed);

static constexpr H input = INT64_MIN, integer = 0x7123456789abcdef;
static constexpr double number = -123.25;
static H first, second;
enum Failure { None, Acquire, Inspect, Returned };
enum Path { Imported, Inner, Outer, Mixed, Borrowed };
static Path path;
static H released[3];
static Failure fail;
static bool two;
static unsigned calls, drops;

static void acquire(H source) {
    assert(source == input && !calls && !drops);
    ++calls;
    if (fail == Acquire) throw Acquire;
}

extern "C" Words acquire_oo(H h) { acquire(h); return {first, second}; }
extern "C" Words acquire_ob(H h) { acquire(h); return {first, h}; }
extern "C" Words acquire_oi(H h) { acquire(h); return {first, integer}; }
extern "C" Words acquire_io(H h) { acquire(h); return {integer, first}; }
extern "C" Number acquire_of(H h) { acquire(h); return {first, number}; }
extern "C" Reversed acquire_fo(H h) { acquire(h); return {number, first}; }

extern "C" H inspect_pair(H x, H y) {
    if (path != Imported) {
        assert(!drops && (!calls || (path == Outer && calls == 1)));
        assert(x == (calls ? second : first) && y == (calls ? first : second));
        ++calls;
        if (fail == (calls == 1 ? Inspect : Returned)) throw fail;
        return integer;
    }
    assert(calls == 1 && !drops && x == first && y == (two ? second : input));
    ++calls;
    if (fail == Inspect) throw Inspect;
    return integer;
}

extern "C" void drop_managed(H h) noexcept {
    assert(std::uncaught_exceptions() == (fail == None ? 0 : 1));
    if (path != Imported) {
        assert(calls && drops < 3);
        released[drops++] = h;
        return;
    }
    assert(calls == (fail == Acquire ? 1u : 2u));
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

static void transfer(Failure mode) {
    fail = mode;
    calls = drops = 0;
    try {
        if (path == Mixed) {
            Reversed out = transfer_mixed({first, number}, {0.5, second});
            assert(out.value == number + 0.5 && out.owner == first);
            assert(drops == 1 && released[0] == second);
        } else {
            Words in{first, second};
            Words out = path == Outer ? transfer_outer(input, in) : transfer_inner(in);
            assert(out.first == second && out.second == first);
            if (path == Outer) assert(drops == 1 && released[0] == input);
            else assert(!drops);
        }
        assert(mode == None);
    } catch (Failure origin) {
        assert(mode != None && origin == mode);
        // The owner order reverses when the inner function returns.
        // The outer caller's independent owner is released last.
        assert(drops == (path == Outer ? 3u : 2u));
        assert(released[0] == (mode == Returned ? first : second));
        assert(released[1] == (mode == Returned ? second : first));
        if (path == Outer) assert(released[2] == input);
    }
    assert(calls == (path == Outer && mode != Inspect ? 2u : 1u));
    assert(!std::uncaught_exceptions());
}

extern "C" H borrow_outer(Words, H);
extern "C" H borrow_swap(Words);

extern "C" H observe_number(Words pair) {
    assert(pair.first == first && pair.second == integer && !calls && !drops);
    ++calls;
    if (fail == Inspect) throw Inspect;
    return input;
}

extern "C" H observe_both(Words pair) {
    assert(pair.first == second && pair.second == first && !calls && !drops);
    ++calls;
    if (fail == Inspect) throw Inspect;
    return integer;
}

static void borrowed(Failure mode, bool owns) {
    path = Borrowed;
    fail = mode;
    calls = drops = 0;
    try {
        Words fields{first, second};
        H result = owns ? borrow_outer(fields, integer) : borrow_swap(fields);
        assert(mode == None && result == (owns ? input : integer));
    } catch (Failure origin) {
        assert(mode == Inspect && origin == Inspect);
    }
    assert(calls == 1 && drops == (owns ? 1u : 0u));
    if (owns) assert(released[0] == second);
    assert(!std::uncaught_exceptions());
}

int main() {
    check(managed_oo, integer, true);
    check(managed_oi, integer, false);
    check(managed_ob, integer, false);
    check(managed_io, integer, false);
    check(managed_of, number, false);
    check(+[](H h) { return managed_fo(h, acquire_fo); }, number, false);
    for (bool alias : {false, true}) {
        first = INT64_MAX;
        second = alias ? first : -97;
        for (bool owns : {false, true}) {
#ifndef NO_CLEANUP
            borrowed(Inspect, owns);
#endif
            borrowed(None, owns);
        }
    }
    for (Path route : {Inner, Outer, Mixed}) {
        path = route;
        for (bool alias : {false, true}) {
            first = alias ? input : INT64_MAX;
            second = alias ? input : -97;
#ifndef NO_CLEANUP
            transfer(Inspect);
            if (path == Outer) transfer(Returned);
#endif
            transfer(None);
        }
    }
}
