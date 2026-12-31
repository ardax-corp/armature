#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>

using H = std::int64_t;
struct Triple { H first, second, third; };

static constexpr H a = INT64_MIN, b = INT64_MAX, c = 0x3210123456789abc, d = -97;
static bool indirect, fail;
static unsigned calls, drops;

extern "C" Triple buffer_step(H x1, H x2, H x3, H x4, H x5, H x6, H x7, H x8, H x9) {
    assert(!calls && !drops);
    assert(x1 == d && x2 == 2 && x3 == 3 && x4 == 4 && x5 == 5);
    assert(x6 == a && x7 == 7 && x8 == c && x9 == b);
    ++calls;
    if (fail) throw Triple{x6, x9, x8};
    return {x1 ^ x6, x8, x9};
}

extern "C" void drop_buffer_owner(H owner) noexcept {
    assert(fail && calls == 1 && std::uncaught_exceptions() == 1);
    if (indirect) {
        assert(!drops && owner == (a ^ c));
    } else {
        constexpr H order[] = {b, d, c, a};
        assert(drops < 4 && owner == order[drops]);
    }
    ++drops;
}

extern "C" Triple buffer_direct(H, H, H, H);
extern "C" Triple buffer_indirect(H, H, H, H, decltype(&buffer_step));

#ifdef __aarch64__
// No explicit destination argument appears in the C producer's signature.
namespace hfa {
using Token = std::int64_t;
constexpr Token owner = INT64_MIN + 712;
static bool fail;
static unsigned drops;

extern "C" void drop_hfa(Token value) noexcept {
    assert(value == owner && !drops && std::uncaught_exceptions() == 1);
    ++drops;
}

template<class Fields>
static Fields produce(Token value, double seed) {
    assert(value == owner && seed == -1.25);
    if (fail) throw value;
    Fields out{};
    for (auto &element : out.data) element = seed++;
    return out;
}

template<class T, int N>
static void check(T *(*receive)(T *, Token, double)) {
    for (bool throwing : {false, true, false}) {
        fail = throwing;
        drops = 0;
        T buffer[N + 2]{};
        try {
            auto result = receive(buffer + 1, owner, -1.25);
            assert(!fail && !drops && result == buffer + 1);
            for (int i = 0; i < N; ++i) assert(result[i] == -1.25 + i);
        } catch (Token value) {
            assert(fail && value == owner && drops == 1);
            for (T element : buffer) assert(element == 0);
        }
        assert(buffer[0] == 0 && buffer[N + 1] == 0);
    }
}

#define HFA(tag, T, N) \
    struct Fields_##tag { T data[N]; }; \
    extern "C" T *receive_##tag(T *, Token, double); \
    extern "C" Fields_##tag produce_##tag(Token value, double seed) { \
        return produce<Fields_##tag>(value, seed); \
    }
HFA(f3, float, 3)
HFA(f4, float, 4)
HFA(d3, double, 3)
HFA(d4, double, 4)
#undef HFA

static void run() {
    check<float, 3>(receive_f3);
    check<float, 4>(receive_f4);
    check<double, 3>(receive_d3);
    check<double, 4>(receive_d4);
}
}
#endif

int main() {
#ifdef __aarch64__
    hfa::run();
#endif
    for (bool pointer : {false, true}) {
        indirect = pointer;
        for (bool throwing : {false, true, false}) {
            fail = throwing;
            calls = drops = 0;
            try {
                Triple result = pointer ? buffer_indirect(a, b, c, d, buffer_step)
                                        : buffer_direct(a, b, c, d);
                assert(!fail && !drops && result.second == c);
                assert(result.first == (pointer ? b : (d ^ a)));
                assert(result.third == (pointer ? (d ^ a) : b));
            } catch (const Triple &error) {
                assert(fail && error.first == a && error.second == b && error.third == c);
                assert(drops == (pointer ? 1u : 4u));
            }
            assert(calls == 1 && !std::uncaught_exceptions());
        }
    }
}
