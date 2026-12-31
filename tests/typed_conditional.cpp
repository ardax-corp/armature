// The inner definition owns the temporary. The original remains the outer
// definition's responsibility until the imported hook returns a nonzero owner.
#include <cassert>
#include <cstdint>
#include <exception>
#include <initializer_list>

using H = std::int64_t;
extern "C" H conditional_outer(H original, H temporary, H mode);

static constexpr H original = INT64_MIN, replacement = INT64_MAX;
enum Mode : H { Fail = 0, Same = 1, Replace = 2, Throw = -1 };
struct Exception { H owner; };
static Mode mode;
static H temporary;
static unsigned calls, drops;

extern "C" H conditional_try(H owner, H requested) {
    assert(owner == original && requested == mode && !calls && !drops);
    ++calls;
    if (mode == Throw) throw Exception{owner};
    if (mode == Fail) return 0;
    return mode == Same ? owner : replacement;
}

extern "C" void conditional_drop(H owner) noexcept {
    assert(calls == 1 && drops < (mode == Throw ? 2u : 1u));
    assert(owner == (drops == 0 ? temporary : original));
    assert(std::uncaught_exceptions() == (mode == Throw ? 1 : 0));
    ++drops;
}

static void check(Mode requested) {
    mode = requested;
    calls = drops = 0;
    try {
        H result = conditional_outer(original, temporary, mode);
        // Failure preserves the original. Neither live result may be dropped.
        assert(mode != Throw && result == (mode == Replace ? replacement : original));
        assert(drops == 1);
    } catch (const Exception &error) {
        assert(mode == Throw && error.owner == original && drops == 2);
    }
    assert(calls == 1 && !std::uncaught_exceptions());
}

int main() {
    // Equal handle bits can denote distinct owners, including a temporary
    // aliasing the replacement returned to the outer caller.
    for (H token : {H{42}, original, replacement}) {
        temporary = token;
        for (Mode retry : {Same, Replace, Fail}) {
            check(Throw);
            check(retry);
        }
    }
}
