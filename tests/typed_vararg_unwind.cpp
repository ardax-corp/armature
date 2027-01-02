// Throw at each site separately. The original exception must reach the caller
// after cleanup, and the private owner must never displace a variadic argument.
#include "unwinding.h"
#include <cassert>
#include <cstdarg>
#include <cstdint>
#include <exception>

using Word = std::int64_t;
static int fail_at, calls, drops;

extern "C" Word first_call(int tag, ...) {
    assert(tag == 17 && calls == 0 && drops == 0);
    va_list args;
    va_start(args, tag);
    double x = va_arg(args, double);
    Word y = va_arg(args, Word);
    va_end(args);
    assert(x == 4.25 && y == INT64_MAX);
    if (++calls == fail_at) throw y;
    return -42;
}

extern "C" Word second_call(int tag, ...) {
    assert(tag == 17 && calls == 1 && drops == 0);
    va_list args;
    va_start(args, tag);
    double x = va_arg(args, double);
    Word y = va_arg(args, Word);
    va_end(args);
    assert(x == 4.25 && y == -42);
    if (++calls == fail_at) throw y;
    return 99;
}

extern "C" void drop_ref(Word h) noexcept {
    assert(h == INT64_MIN && drops == 0);
    assert(releasing(fail_at != 0));
    ++drops;
}

extern "C" Word run_both(Word, decltype(&second_call), int, double, Word);

int main() {
    for (fail_at = 0; fail_at <= 2; ++fail_at) {
        calls = drops = 0;
        try {
            auto result = run_both(INT64_MIN, second_call, 17, 4.25, INT64_MAX);
            assert(!fail_at && result == 99);
        } catch (Word original) {
            assert(fail_at && original == (fail_at == 1 ? INT64_MAX : -42));
        }
        assert(drops == 1 && calls == (fail_at == 1 ? 1 : 2));
    }
}
