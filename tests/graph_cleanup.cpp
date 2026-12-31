// Distinguish two protected calls to the same function and an unprotected
// call in the alternate branch. All four paths can throw through the graph.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iterator>

using Word = int64_t;
extern "C" Word process(Word owner, Word x);
extern "C" Word choose(Word owner, Word x);

enum Event { Step, LeaveStep, First, Second, LeaveCaller, Caught, Destroyed };
static Event events[10];
static unsigned count;
static Word handle, input;
static int calls, throw_on;

static void record(Event event) {
    assert(count < std::size(events));
    events[count++] = event;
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
    assert(owner == handle && std::uncaught_exceptions() == 1);
    record(First);
}

extern "C" void drop_second(Word owner) noexcept {
    assert(owner == handle && std::uncaught_exceptions() == 1);
    record(Second);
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
    }
}
