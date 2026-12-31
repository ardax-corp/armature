// Only the trap reporter unwinds through generated code. A fallible row
// hook catches locally so the caller can release the owner first.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>
#include <iterator>
#include <utility>

using H = int64_t;
extern "C" H live_at(H, H, H);
extern "C" H live_twice(H, H, H);
extern "C" H live_join(bool, H, H);

static constexpr H rows = INT64_MIN, row = INT64_MAX, copy = INT64_MIN + 17;
static H shared, current;
static int owners;

enum Event { None, Length, Borrow, Retain, Share, DropOriginal, Read, DropLast, Report, Unwind };
static Event history[12];
static unsigned count;

static void record(Event event) {
    assert(count < std::size(history));
    history[count++] = event;
}

static void verify(std::initializer_list<Event> expected) {
    assert(!owners && std::equal(expected.begin(), expected.end(), history, history + count));
    count = 0;
}

extern "C" H test_length(H h) {
    record(Length);
#ifdef TRY_ROW
    assert(h == rows);
    return 1;
#else
    if (h == rows) return 1;
    assert(owners == 1 && h == current);
    return 4;
#endif
}

extern "C" H test_borrow(H h, H i) {
    assert(h == rows && i == 0);
    record(Borrow);
    return row;
}

extern "C" H test_retain(H h) {
    assert(h == row && !owners);
    record(Retain);
    ++owners;
    return current = h;
}

extern "C" H test_share(H h) {
    assert(h == row && owners == 1);
    record(Share);
    ++owners;
    return current = shared;
}

extern "C" void test_release(H h) {
    assert((owners == 2 && h == row) || (owners == 1 && h == current));
    record(owners == 2 ? DropOriginal : DropLast);
    --owners;
}

#ifdef TRY_ROW
struct ReadResult { H value, status; };
struct HookError { Event operation; H handle; };
static std::exception_ptr pending;
static Event fail_at;
static H reported_site;

static void access_row(H h, Event operation) {
    assert(owners == 1 && h == current && !pending);
    record(operation);
    if (operation == fail_at) throw HookError{operation, h};
}

extern "C" H try_share(H h) noexcept {
    try {
        access_row(h, Share);
        ++owners;
        return current = shared;
    } catch (...) {
        pending = std::current_exception();
        return 0;
    }
}

extern "C" H try_length(H h) noexcept {
    try {
        access_row(h, Length);
        return 4;
    } catch (...) {
        pending = std::current_exception();
        return -42;
    }
}

extern "C" ReadResult try_read(H h, H i) noexcept {
    assert(i == 3);
    try {
        access_row(h, Read);
        return {42, 0};
    } catch (...) {
        pending = std::current_exception();
        return {-1, INT64_MIN};
    }
}
#else
extern "C" H test_read(H h, H i) {
#ifdef CUBE
    assert(owners == 1 && h == current && i == 1);
#else
    assert(owners == 1 && h == current && i == 3);
#endif
    record(Read);
    return 42;
}
#endif

struct Trap { H reason, site; };
struct Guard {
    ~Guard() { record(Unwind); }
};

extern "C" H report(H reason, H site) {
    assert(!owners);
    record(Report);
#ifdef TRY_ROW
    if (pending) {
        assert(reason == 0);
        reported_site = site;
        std::rethrow_exception(std::exchange(pending, nullptr));
    }
#endif
    throw Trap{reason, site};
}

template<class Call>
static void check(Call call, H bad, H reason, H site, std::initializer_list<Event> failure,
                  H good, std::initializer_list<Event> success) {
    try {
        Guard guard;
        call(bad);
        assert(false);
    } catch (const Trap &trap) {
        assert(trap.reason == reason && trap.site == site);
        verify(failure);
    }
    // Re-enter the same generated function with the original rows after catch.
    H result = call(good);
    assert(result == 42);
    verify(success);
}

#ifdef TRY_ROW
template<class Call>
static void check_hooks(Call call, H site, std::initializer_list<Event> success, H share_site = -1) {
    for (Event op : {Share, Length, Read}) {
        if (op == Share && share_site < 0) continue;
        fail_at = op;
        reported_site = -1;
        try {
            Guard guard;
            call();
            assert(false);
        } catch (const HookError &error) {
            assert(!pending && reported_site == (op == Share ? share_site : site));
            assert(error.operation == op && error.handle == current);
            // A failed share leaves only the original row. No inner
            // length, read or second release may run before reporting.
            auto until = std::find(success.begin() + 1, success.end(), op) + 1;
            const auto tail = {DropLast, Report, Unwind};
            assert(!owners && count == (until - success.begin()) + tail.size());
            assert(std::equal(success.begin(), until, history));
            assert(std::equal(tail.begin(), tail.end(), history + count - tail.size()));
            count = 0;
        }
        fail_at = None;
        H result = call();
        assert(result == 42);
        verify(success);
    }
}
#endif

int main() {
    const auto overflow = {Length, Borrow, Retain, Share, DropOriginal, DropLast, Report, Unwind};
    const auto read = {Length, Borrow, Retain, Share, DropOriginal, Length, Read, DropLast};
    for (H token : {row, copy}) {
        shared = token;
#ifdef TRY_ROW
        check_hooks([] { return live_at(rows, 0, 0); }, 7, read, 8);
        check_hooks([] { return live_twice(rows, 0, -1); }, 8, read, 9);
#endif
#ifdef CUBE
        // The first cube fits for 128. Cubing 2^21 fails at the original
        // power site in the second call. Re-enter with 1 after each catch.
        check([](H j) { return live_at(rows, 0, j); }, INT64_MAX, 1, 2, overflow, 1, read);
        check([](H j) { return live_twice(rows, 0, j); }, 128, 1, 2, overflow, 1, read);
#else
        // increment -> flip -> live_at. The original add fails at v2.
        check([](H j) { return live_at(rows, 0, j); }, INT64_MAX, 1, 2, overflow, 0, read);
        // The second flip reaches the multiplication at v3.
        check([](H j) { return live_twice(rows, 0, j); },
              INT64_MAX / 3 - 1, 1, 3, overflow, -1, read);
        // Both helpers succeed but the resulting index is outside the row.
        check([](H j) { return live_twice(rows, 0, j); }, 0, 5, 8,
              {Length, Borrow, Retain, Share, DropOriginal, Length, DropLast, Report, Unwind}, -1, read);
#endif
    }
#ifdef TRY_ROW
    check_hooks([] { return live_join(true, rows, 0); }, 12,
                {Length, Borrow, Retain, Length, Read, DropLast});
#endif
    check([](H j) { return live_join(true, rows, j); }, INT64_MAX, 1, 2,
          {Length, Borrow, Retain, DropLast, Report, Unwind},
#ifdef CUBE
          1,
#else
          0,
#endif
          {Length, Borrow, Retain, Length, Read, DropLast});
}
