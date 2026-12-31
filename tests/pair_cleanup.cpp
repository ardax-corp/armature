#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>

using H = std::int64_t;
struct Pair { H first, second; };

#ifdef PAIR_TYPED
// Typed owner parameters must also be consumed on the normal edge.
extern "C" Pair pair_guard(H owner, H seed, H a, H b);
static constexpr bool drop_on_return = true;
#else
extern "C" Pair pair_guard(H seed, H a, H b);
static constexpr bool drop_on_return = false;
#endif

static constexpr H a = INT64_MIN, b = INT64_MAX;
static H seed;
static bool fail;
static unsigned calls, drops;

extern "C" Pair pair_step(Pair input, H token) {
    assert(!calls && !drops && token == seed);
    assert(input.first == b && input.second == a);
    ++calls;
    if (fail) throw input;
    return {input.second ^ token, input.first ^ token};
}

extern "C" void drop_pair_owner(H owner) noexcept {
    assert(calls == 1 && !drops && owner == (seed ^ 123));
    assert(std::uncaught_exceptions() == (fail ? 1 : 0));
    ++drops;
}

#ifdef PAIR_INDIRECT
extern "C" Pair stack_step(H x1, H x2, H x3, H x4, H x5, H x6, H x7, Pair input, H token) {
    assert(x1 == 1 && x2 == 2 && x3 == 3 && x4 == 4 && x5 == 5 && x6 == 6 && x7 == 7);
    return pair_step(input, token);
}
extern "C" Pair pair_indirect(H, H, H, decltype(&stack_step));
#endif

static void check(Pair (*invoke)()) {
    for (H token : {H{0x7123456789abcdef}, H{-131}}) {
        seed = token;
        for (bool throwing : {false, true, false}) {
            fail = throwing;
            calls = drops = 0;
            try {
                Pair result = invoke();
                assert(!fail && result.first == (a ^ seed) && result.second == (b ^ seed));
                assert(drops == drop_on_return);
            } catch (Pair payload) {
                assert(fail && payload.first == b && payload.second == a);
                assert(drops == 1);
            }
            assert(calls == 1 && !std::uncaught_exceptions());
        }
    }
}

int main() {
#ifdef PAIR_TYPED
    check([] { return pair_guard(seed ^ 123, seed, a, b); });
#else
    check([] { return pair_guard(seed, a, b); });
#endif
#ifdef PAIR_INDIRECT
    check([] { return pair_indirect(seed, a, b, stack_step); });
#endif
}
