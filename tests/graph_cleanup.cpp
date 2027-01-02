// Check per-call cleanup, unprotected calls and ordered release of multiple owners.
#include "unwinding.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iterator>

using Word = int64_t;
extern "C" Word pressure(Word owner, Word x);
extern "C" Word process(Word owner, Word x);
extern "C" Word choose(Word owner, Word x);
extern "C" Word batch(Word, Word, Word, Word, Word, Word);

enum Event { Step, LeaveStep, First, Second, Last, Middle, Released, LeaveCaller, Caught, Destroyed };
static Event events[10];
// The runtime destroys the exception after the last statement of the handler.
// Clang for Windows would keep the count from before that.
static volatile unsigned count;
static Word handle, input;
static int calls, throw_on;

static void record(Event event) {
    assert(count < std::size(events));
    events[count] = event;
    count = count + 1;
}

static void verify(std::initializer_list<Event> expected) {
    assert(std::equal(expected.begin(), expected.end(), events, events + count));
    count = 0;
    calls = 0;
}

struct Scope {
    Event exit;
    ~Scope() { record(exit); }
};

struct Failure {
    Word owner, value;
    Failure(Word h, Word v) : owner(h), value(v) {}
    Failure(const Failure &) = delete;
    ~Failure() { record(Destroyed); }
};

static Word next(Word value) { return value * 3 + 17; }

extern "C" Word step(Word owner, Word value) {
    Scope scope{LeaveStep};
    record(Step);
    assert(owner == handle && value == (calls ? next(input) : input));
    if (++calls == throw_on) throw Failure(owner, value);
    return next(value);
}

extern "C" void drop_first(Word owner) noexcept {
    assert(owner == handle && releasing(true));
    record(First);
}

extern "C" void drop_second(Word owner) noexcept {
    assert(owner == handle && releasing(true));
    record(Second);
}

// The outgoing owners occupy positions 0, 2 and 5. Distinct high bits
// expose truncation and accidental use of the incoming argument order.
static constexpr Word middle = INT64_C(0x1234567887654321);
static constexpr Word last = -INT64_C(0x3210000000000000);

static Word run_batch(Word owner, Word x) {
    return batch(middle, x, last, -3, 7, owner);
}

extern "C" Word batch_step(Word a, Word x, Word b, Word y, Word z, Word c) {
    assert(a == handle && b == middle && c == last && y == 7 && z == -3);
    return step(a, x);
}

extern "C" void drop_last(Word owner) noexcept {
    assert(owner == last && releasing(true));
    record(Last);
}

extern "C" void drop_middle(Word owner) noexcept {
    assert(owner == middle && releasing(true));
    record(Middle);
}

extern "C" double wide_step(Word x, double scale, Word a, Word b, Word c, Word d, Word e, Word f,
                            double bias, Word g, Word h, Word i, Word j) {
    assert(scale == 0.75 && bias == -0.75);
    assert(a == handle && b == 3 && c == 4 && d == 5 && e == 6 && f == 7);
    assert(g == 9 && h == middle && i == 11 && j == last);
    return static_cast<double>(step(a, x)) + scale;
}

extern "C" double via_name(Word, Word, Word, Word, double, double);
extern "C" double via_pointer(Word, Word, Word, Word, double, double, decltype(&wide_step));

template<bool indirect>
static Word run_wide(Word owner, Word x) {
    double result = indirect ? via_pointer(owner, x, middle, last, -0.75, 0.75, wide_step)
                             : via_name(owner, x, middle, last, -0.75, 0.75);
    // The live bias cancels the fractional part from the callee.
    assert(result == static_cast<double>(next(x)));
    return static_cast<Word>(result);
}

extern "C" Word probe(Word x) {
    return step(handle, x);
}

// The last release is the original owner (mask zero). No generated
// parameter or computed token is passed to probe except the scalar x.
static unsigned dropped;
extern "C" void drop_value(Word owner) noexcept {
    assert(releasing(true) && dropped < 33);
    assert(count == 2 && events[1] == LeaveStep);
    assert(owner == (handle ^ (32 - dropped)));
    if (++dropped == 33) record(Released);
}

extern "C" Word remapped(Word owner, Word x, Word *lanes);

struct Lanes {
    alignas(16) Word data[2];
    ~Lanes() {
        // Check the in-place vector result on normal return and on unwinding.
        assert(data[0] == (handle == INT64_MAX ? 25 : 0));
        assert(data[1] == input * 25);
    }
};

static Word run_remapped(Word owner, Word x) {
    Lanes lanes{{owner == INT64_MAX ? 1 : 0, x}};
    Word result = remapped(owner, x, lanes.data);
    return result ^ (x * 25);
}

extern "C" void drop_remapped(Word owner) noexcept {
    // Adding the unsigned low word -25 carries exactly when lane zero is 25.
    uint64_t high = static_cast<uint64_t>(handle) + 7 + (handle == INT64_MAX);
    assert(releasing(true) && static_cast<uint64_t>(owner) == high);
    record(Released);
}

using Graph = Word (*)(Word, Word);
static void normal(Graph graph) {
    throw_on = 0;
    Word result = graph(handle, input);
    if (graph == process) {
        assert(result == next(next(input)) + input);
        verify({Step, LeaveStep, Step, LeaveStep});
    } else {
        assert(result == next(input));
        verify({Step, LeaveStep});
    }
}

static void check(Graph graph, Word x, int site, std::initializer_list<Event> expected) {
    input = x;
    normal(graph);
    throw_on = site;
    try {
        Scope caller{LeaveCaller};
        graph(handle, input);
        assert(false);
    } catch (const Failure &failure) {
        assert(!std::uncaught_exceptions() && failure.owner == handle);
        assert(calls == site && failure.value == (site == 1 ? input : next(input)));
        record(Caught);
    }
    verify(expected);
    normal(graph);
}

int main() {
    // A nonzero argument with a zero low word must take the protected arm.
    constexpr Word wide = INT64_C(1) << 48;
    for (Word owner : {INT64_MIN, INT64_MAX}) {
        handle = owner;
        check(process, wide + 5, 1, {Step, LeaveStep, First, LeaveCaller, Caught, Destroyed});
        check(process, -wide, 2, {Step, LeaveStep, Step, LeaveStep, Second, LeaveCaller, Caught, Destroyed});
        check(choose, wide, 1, {Step, LeaveStep, First, LeaveCaller, Caught, Destroyed});
        check(choose, 0, 1, {Step, LeaveStep, LeaveCaller, Caught, Destroyed});
        const auto ordered = {Step, LeaveStep, Last, First, Middle, LeaveCaller, Caught, Destroyed};
        check(run_batch, wide + 13, 1, ordered);
        check(run_wide<false>, wide + 19, 1, ordered);
        check(run_wide<true>, -wide - 23, 1, ordered);
        dropped = 0;
        check(pressure, wide - 11, 1, {Step, LeaveStep, Released, LeaveCaller, Caught, Destroyed});
        assert(dropped == 33);
        check(run_remapped, -wide + 17, 1, {Step, LeaveStep, Released, LeaveCaller, Caught, Destroyed});
    }
}
