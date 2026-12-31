// A generated caller must not release a handle already transferred to
// another generated frame, including when that frame's callback throws.
#include <cassert>
#include <cstdint>
#include <exception>

using Handle = std::int64_t;
static constexpr Handle first = INT64_MIN, second = INT64_MAX;
static bool fail;
static unsigned drops;

extern "C" Handle observe(Handle borrowed) {
    assert(borrowed == second && drops == 0);
    if (fail) throw borrowed;
    return 42;
}

extern "C" void drop_ref(Handle h) noexcept {
    assert(drops < 2 && h == (drops == 0 ? second : first));
    assert(std::uncaught_exceptions() == static_cast<int>(fail));
    ++drops;
}

extern "C" Handle outer(Handle, Handle, decltype(&observe));

int main() {
    for (int i = 0; i < 3; ++i) {
        fail = i == 1;
        drops = 0;
        try {
            auto result = outer(first, second, observe);
            assert(!fail && result == 42);
        } catch (Handle original) {
            assert(fail && original == second);
        }
        assert(drops == 2);
    }
}
