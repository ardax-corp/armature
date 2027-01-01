// Throw through ordinary calls with vectors in registers and on the stack.
#include <cassert>
#include <cstdint>
#include <cstring>
#include <exception>
#include <initializer_list>

using Word = std::int64_t;
using Vector = std::int32_t __attribute__((vector_size(16)));

struct Failure {
    Word id;
    Vector lanes;
};

static int fail_at, calls, drops, hidden_drops;
static constexpr Word first = INT64_MIN, middle = 0x123456789abcdef, last = INT64_MAX;
static constexpr Word hidden = -77;
static constexpr double scalar = -13.625;
static constexpr int narrow = -9;
static const Vector x = {1, -2, 3, INT32_MIN}, y = {INT32_MAX, 6, -7, 8};
static const Vector result[] = {{11, 12, 13, 14}, {-21, -22, -23, -24}};

static bool same(Vector a, Vector b) { return !std::memcmp(&a, &b, sizeof a); }

static Vector check(int step, Word owner, Vector v1, double d, int i, Vector v2, Word mid,
                    Vector v3, Vector v4, Word p, Vector v5, Vector v6, Vector v7, Vector v8,
                    Vector v9, Word q, Word r, Word s, Word t, Word u, Vector v10, Word end) {
    ++calls;
    assert(calls == step && !drops && !hidden_drops);
    assert(owner == first && mid == middle && end == last && p == hidden);
    assert(q == first && r == middle && s == last && t == first && u == middle);
    assert(d == scalar && i == narrow);
    assert(same(v1, x) && same(v3, x) && same(v5, x) && same(v7, x) && same(v9, x));
    assert(same(v2, y) && same(v4, y) && same(v6, y) && same(v8, y));
    assert(same(v10, step == 1 ? y : result[0]));
    if (fail_at == step) throw Failure{first + step, v10};
    return result[step - 1];
}

#define PARAMETERS Word a, Vector b, double c, int d, Vector e, Word f, Vector g, Vector h, \
    Word i, Vector j, Vector k, Vector l, Vector m, Vector n, Word o, Word p, Word q, Word r, \
    Word s, Vector t, Word u
#define ARGUMENTS a, b, c, d, e, f, g, h, i, j, k, l, m, n, o, p, q, r, s, t, u

extern "C" Vector vector_step(PARAMETERS) { return check(1, ARGUMENTS); }
static Vector callback(PARAMETERS) { return check(2, ARGUMENTS); }

extern "C" void drop_owner(Word owner) noexcept {
    assert(std::uncaught_exceptions() == 1 && calls == fail_at && drops < 3);
    // Each protected call declares its own order.
    const Word order[][3] = {{last, middle, first}, {first, middle, last}};
    assert(owner == order[fail_at - 1][drops]);
    ++drops;
}

extern "C" void drop_hidden(Word owner) noexcept {
    assert(std::uncaught_exceptions() == 1 && drops == 3 && !hidden_drops && owner == hidden);
    ++hidden_drops;
}

using Guard = Vector(Word, Word, Word, Word, decltype(&callback), Vector, Vector, double, int);
extern "C" Guard guard_arguments, guard_values;

static void run(Guard *guard, int expected_hidden) {
    for (int step : {0, 1, 2, 0}) {
        fail_at = step;
        calls = drops = hidden_drops = 0;
        try {
            Vector out = guard(first, middle, last, hidden, callback, x, y, scalar, narrow);
            assert(!step && calls == 2 && !drops && !hidden_drops);
            // The low half of the first result and the high half of the second.
            assert(same(out, Vector{11, 12, -23, -24}));
        } catch (const Failure &original) {
            assert(step && calls == step && drops == 3 && hidden_drops == expected_hidden);
            assert(original.id == first + step);
            assert(same(original.lanes, step == 1 ? y : result[0]));
        }
    }
}

int main() {
    run(guard_arguments, 0);
    run(guard_values, 1);
}
