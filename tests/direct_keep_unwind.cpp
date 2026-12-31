// The compact hook catches locally. Only the trap reporter unwinds across
// generated code, after the temporary owner has been released.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <utility>

using H = std::int64_t;
extern "C" H write_text(H, H, H);
static constexpr H rows = 1, old = 2, source = INT64_MAX, copy = INT64_MIN;
static H slot = old, temporary, prepared;
static bool fail_keep;
static std::exception_ptr pending;

enum Event { Retain, Compact, Caught, Length, Release, Store, Report, Unwind };
static Event events[8];
static unsigned count;

static void record(Event e) {
    assert(count < std::size(events));
    events[count++] = e;
}

static void verify(std::initializer_list<Event> expected) {
    assert(!temporary && !pending);
    assert(std::equal(expected.begin(), expected.end(), events, events + count));
    count = 0;
}

struct CompactError { H input; };
struct BoundsError {};
struct Frame {
    ~Frame() { record(Unwind); }
};

extern "C" H test_retain(H h) {
    assert(h == source && !temporary && !pending);
    record(Retain);
    return temporary = h;
}

extern "C" H try_keep(H h) noexcept {
    assert(h == source && h == temporary);
    record(Compact);
    try {
        if (fail_keep) throw CompactError{h};
        // On success the retained input becomes the prepared owner.
        return temporary = prepared;
    } catch (...) {
        pending = std::current_exception();
        record(Caught);
        return 0;
    }
}

extern "C" H test_length(H h) {
    assert(h == rows && temporary == prepared && !pending);
    record(Length);
    return 1;
}

extern "C" void test_replace(H h, H i, H value) {
    assert(h == rows && i == 0 && value == prepared && value == temporary && !pending);
    record(Store);
    slot = std::exchange(temporary, 0);
}

extern "C" void test_release(H h) {
    assert(temporary && temporary == h && h == (pending ? source : prepared));
    record(Release);
    temporary = 0;
}

extern "C" H report(H reason, H site) {
    assert(!temporary && slot == old);
    record(Report);
    if (pending) {
        assert(reason == 0 && site == 5); // v5 = host.string_keep
        std::rethrow_exception(std::exchange(pending, nullptr));
    }
    assert(reason == 5 && site == 3); // v3 = storeindex.owned
    throw BoundsError{};
}

static void recover(bool compact_failure, H index) {
    fail_keep = compact_failure;
    try {
        Frame frame;
        write_text(rows, index, source);
        assert(false);
    } catch (const CompactError &error) {
        assert(compact_failure && error.input == source);
        verify({Retain, Compact, Caught, Release, Report, Unwind});
    } catch (const BoundsError &) {
        assert(!compact_failure);
        verify({Retain, Compact, Length, Release, Report, Unwind});
    }
    // Keep the destination and source alive through the catch. A second
    // invocation transfers ownership to the slot without a stale exception.
    assert(slot == old);
    fail_keep = false;
    H result = write_text(rows, 0, source);
    assert(result == 0 && slot == prepared);
    verify({Retain, Compact, Length, Store});
    slot = old;
}

int main() {
    for (H h : {source, copy}) {
        prepared = h;
        recover(true, 0);
        recover(true, -1); // compaction precedes the bounds check
        recover(false, -1);
        recover(false, 1);
    }
}
