// A throwing hook still owns its input at the throw point. The generated
// landing pad must discharge that obligation before resuming the exception.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <utility>

using H = int64_t;
extern "C" H write_text(H, H, H);

static constexpr H rows = 1, old = 2, source = INT64_MAX, copy = INT64_MIN;
static H slot, temporary, prepared;
enum class Failure { None, Keep, Length, Zero, Bounds };
static Failure failure;

enum Event { Retain, Keep, Length, LeaveHook, Release, Store, Report, LeaveCaller };
static Event events[8];
static unsigned count;

static void record(Event e) {
    assert(count < std::size(events));
    events[count++] = e;
}

static void verify(std::initializer_list<Event> expected) {
    assert(!temporary && !std::uncaught_exceptions());
    assert(std::equal(expected.begin(), expected.end(), events, events + count));
    count = 0;
}

struct Scope {
    Event exit;
    ~Scope() { record(exit); }
};

struct HookError { Failure origin; H owner; };
struct Trap { H reason, site; };

extern "C" H test_retain(H h) noexcept {
    assert(h == source && !temporary);
    record(Retain);
    return temporary = h;
}

extern "C" H try_keep(H h) {
    assert(h == source && h == temporary);
    record(Keep);
    if (failure == Failure::Keep) {
        Scope scope{LeaveHook};
        throw HookError{Failure::Keep, h};
    }
    if (failure == Failure::Zero) return 0;
    // Only a successful keep transfers the retained input.
    return temporary = prepared;
}

extern "C" H test_length(H h) {
    assert(h == rows && temporary == prepared);
    record(Length);
    if (failure == Failure::Length) {
        Scope scope{LeaveHook};
        throw HookError{Failure::Length, temporary};
    }
    return 1;
}

extern "C" void test_release(H h) noexcept {
    bool unwinding = failure == Failure::Keep || failure == Failure::Length;
    assert(std::uncaught_exceptions() == (unwinding ? 1 : 0));
    assert(temporary && h == temporary);
    assert(h == (failure == Failure::Keep || failure == Failure::Zero ? source : prepared));
    record(Release);
    temporary = 0;
}

extern "C" void test_replace(H h, H i, H value) noexcept {
    assert(h == rows && i == 0 && value == temporary && value == prepared);
    record(Store);
    slot = std::exchange(temporary, 0);
}

extern "C" H report(H reason, H site) {
    assert(!temporary && !std::uncaught_exceptions());
    record(Report);
    throw Trap{reason, site};
}

static void success() {
    failure = Failure::None;
    H result = write_text(rows, 0, source);
    assert(result == 0 && slot == prepared);
    verify({Retain, Keep, Length, Store});
}

static void recover(H previous, Failure mode, H index) {
    slot = previous;
    failure = mode;
    try {
        Scope scope{LeaveCaller};
        write_text(rows, index, source);
        assert(false);
    } catch (const HookError &error) {
        assert(error.origin == mode);
        if (mode == Failure::Keep) {
            assert(error.owner == source);
            verify({Retain, Keep, LeaveHook, Release, LeaveCaller});
        } else {
            assert(mode == Failure::Length && error.owner == prepared);
            verify({Retain, Keep, Length, LeaveHook, Release, LeaveCaller});
        }
    } catch (const Trap &trap) {
        // The explicit failure paths have released their owners already.
        // Throwing from the reporter must not enter another cleanup.
        if (mode == Failure::Zero) {
            assert(trap.reason == 0 && trap.site == 5);
            verify({Retain, Keep, Release, Report, LeaveCaller});
        } else {
            assert(mode == Failure::Bounds && trap.reason == 5 && trap.site == 3);
            verify({Retain, Keep, Length, Release, Report, LeaveCaller});
        }
    }
    assert(slot == previous);
    success();
}

int main() {
    for (H token : {source, copy}) {
        prepared = token;
        for (H prior : {old, source}) {
            recover(prior, Failure::Keep, 0);
            recover(prior, Failure::Length, 0);
            recover(prior, Failure::Zero, -1);
            recover(prior, Failure::Bounds, INT64_MIN);
            recover(prior, Failure::Bounds, 1);
        }
    }
}
