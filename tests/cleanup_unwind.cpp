// An exception crosses one or two generated cleanup frames. Only the C++
// caller catches it. No host hook may replace the exception or throw again.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iterator>

using Word = int64_t;
extern "C" Word guarded_read(Word owner, Word value);
extern "C" Word guarded_next(Word owner, Word value);
extern "C" Word plain_next(Word owner, Word value);

enum Event { Read, LeaveRead, Inner, Outer, LeaveCaller, Catch, Destroy };
static Event events[8];
static unsigned count;
static Word expected_owner, expected_value;
static bool fail;

static void record(Event event) {
    assert(count < std::size(events));
    events[count++] = event;
}

static void verify(std::initializer_list<Event> expected) {
    assert(std::equal(expected.begin(), expected.end(), events, events + count));
    count = 0;
}

struct Scope {
    Event exit;
    ~Scope() { record(exit); }
};

struct Failure {
    Word owner, value;
    Failure(Word h, Word v) : owner(h), value(v) {}
    Failure(const Failure &) = delete;
    ~Failure() { record(Destroy); }
};

extern "C" Word read_row(Word owner, Word value) {
    Scope scope{LeaveRead};
    assert(owner == expected_owner && value == expected_value);
    record(Read);
    if (fail) throw Failure(owner, value);
    return value ^ owner;
}

extern "C" void release_row(Word owner) noexcept {
    assert(owner == expected_owner && std::uncaught_exceptions() == 1);
    record(Inner);
}

extern "C" void release_outer(Word owner) noexcept {
    assert(owner == expected_owner && std::uncaught_exceptions() == 1);
    record(Outer);
}

using Wrapper = Word (*)(Word, Word);

static void normal(Wrapper call) {
    fail = false;
    Scope scope{LeaveCaller};
    Word result = call(expected_owner, expected_value);
    assert(result == (expected_value ^ expected_owner));
}

static void check(Wrapper call, std::initializer_list<Event> exceptional) {
    normal(call);
    verify({Read, LeaveRead, LeaveCaller});
    fail = true;
    try {
        Scope scope{LeaveCaller};
        call(expected_owner, expected_value);
        assert(false);
    } catch (const Failure &error) {
        assert(!std::uncaught_exceptions());
        assert(error.owner == expected_owner && error.value == expected_value);
        record(Catch);
    }
    verify(exceptional);

    // Re-enter after the catch with different high bits in both arguments.
    std::swap(expected_owner, expected_value);
    normal(call);
    verify({Read, LeaveRead, LeaveCaller});
}

int main() {
    expected_owner = INT64_MIN;
    expected_value = INT64_C(0x1234567887654321);
    assert(plain_next(expected_owner, expected_value) == expected_value + 1);
    check(guarded_read, {Read, LeaveRead, Inner, LeaveCaller, Catch, Destroy});
    check(guarded_next, {Read, LeaveRead, Inner, Outer, LeaveCaller, Catch, Destroy});
    assert(plain_next(expected_owner, -1) == 0);
}
