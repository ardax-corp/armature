// Only the trap reporter throws. The generated caller must release the row
// before entering the failing helper, without relying on C++ cleanup actions.
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <initializer_list>
#include <iterator>

using H = int64_t;
extern "C" H live_at(H, H, H);
extern "C" H live_twice(H, H, H);
extern "C" H live_join(bool, H, H);

static constexpr H rows = INT64_MIN, row = INT64_MAX, copy = INT64_MIN + 17;
static H shared, current;
static int owners;

enum Event { Length, Borrow, Retain, Share, DropOriginal, Read, DropLast, Report, Unwind };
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
    if (h == rows) return 1;
    assert(owners == 1 && h == current);
    return 4;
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

extern "C" H test_read(H h, H i) {
    assert(owners == 1 && h == current && i == 3);
    record(Read);
    return 42;
}

struct Trap { H reason, site; };
struct Guard {
    ~Guard() { record(Unwind); }
};

extern "C" H report(H reason, H site) {
    assert(!owners);
    record(Report);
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

int main() {
    const auto overflow = {Length, Borrow, Retain, Share, DropOriginal, DropLast, Report, Unwind};
    const auto read = {Length, Borrow, Retain, Share, DropOriginal, Length, Read, DropLast};
    for (H token : {row, copy}) {
        shared = token;
        // increment -> flip -> live_at. The original add fails at v2.
        check([](H j) { return live_at(rows, 0, j); }, INT64_MAX, 1, 2, overflow, 0, read);
        // The second flip reaches the multiplication at v3.
        check([](H j) { return live_twice(rows, 0, j); },
              INT64_MAX / 3 - 1, 1, 3, overflow, -1, read);
        // Both helpers succeed but the resulting index is outside the row.
        check([](H j) { return live_twice(rows, 0, j); }, 0, 5, 8,
              {Length, Borrow, Retain, Share, DropOriginal, Length, DropLast, Report, Unwind}, -1, read);
    }
    check([](H j) { return live_join(true, rows, j); }, INT64_MAX, 1, 2,
          {Length, Borrow, Retain, DropLast, Report, Unwind},
          0, {Length, Borrow, Retain, Length, Read, DropLast});
}
