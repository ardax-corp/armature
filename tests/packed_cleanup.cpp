#include "unwinding.h"
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>

using Word = std::int64_t;
using Vector = Word __attribute__((vector_size(16)));
struct Pair { Word low, high; };
static int fail_at, calls, drops;
static constexpr Word left = INT64_MIN, right = INT64_MAX;
static constexpr double scalar = -13.625;

static Vector check(int step, Vector a, Vector b, Vector c, Vector d, Vector e,
                    Vector f, Vector g, Vector h, Vector stack, double x) {
    ++calls;
    assert(calls == step && !drops && x == scalar);
    const Vector lanes[] = {a, b, c, d, e, f, g, h};
    for (int i = 0; i < 8; ++i) {
        assert(lanes[i][0] == 2 * i + 1 && lanes[i][1] == 2 * i + 2);
    }
    assert(stack[0] == (step == 1 ? 17 : left + 17));
    assert(stack[1] == (step == 1 ? 18 : right - 18));
    if (fail_at == step) throw Pair{stack[0], stack[1]};
    return step == 1 ? Vector{left + 17, right - 18} : Vector{stack[1], stack[0]};
}

extern "C" Vector packed_step(Vector a, Vector b, Vector c, Vector d, Vector e,
                              Vector f, Vector g, Vector h, Vector stack, double x) {
    return check(1, a, b, c, d, e, f, g, h, stack, x);
}

static Vector callback(Vector a, Vector b, Vector c, Vector d, Vector e,
                       Vector f, Vector g, Vector h, Vector stack, double x) {
    return check(2, a, b, c, d, e, f, g, h, stack, x);
}

extern "C" void drop_owner(Word owner) noexcept {
    assert(releasing(true) && calls == fail_at && drops < 2);
    // Each protected call declares its own cleanup order.
    const Word order[][2] = {{right, left}, {left, right}};
    assert(owner == order[fail_at - 1][drops]);
    ++drops;
}

extern "C" Pair packed_guard(Word, Word, decltype(&callback), double);

int main() {
    for (int step : {0, 1, 2, 0}) {
        fail_at = step;
        calls = drops = 0;
        try {
            Pair result = packed_guard(left, right, callback, scalar);
            assert(!step && calls == 2 && !drops);
            assert(result.low == right - 18 && result.high == left + 17);
        } catch (Pair original) {
            assert(step && calls == step && drops == 2);
            assert(original.low == (step == 1 ? 17 : left + 17));
            assert(original.high == (step == 1 ? 18 : right - 18));
        }
    }
}
