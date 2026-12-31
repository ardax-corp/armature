// Minimal substitute for the declarations in a generated Coil program header.
struct coil_runtime {
    bool panicked = false;
    mutable unsigned checks = 0;
    unsigned calls = 0;
};
extern "C" int coil_runtime_panicked(const coil_runtime *);

#include "coil_panic.hpp"

#include <cassert>
#include <cstdint>
#include <type_traits>

using armature::coil::checked;
using armature::coil::runtime_panic;
using Word = std::int64_t;

// An embedded export uses the context already attached to this thread.
// The runtime argument to the native wrapper must not reach the export.
static thread_local coil_runtime *attached;

extern "C" int coil_runtime_panicked(const coil_runtime *rt) {
    assert(rt && rt == attached);
    ++rt->checks;
    return rt->panicked;
}

extern "C" Word zero() {
    ++attached->calls;
    return 0;
}

extern "C" double scale(float factor, Word value, double bias) {
    ++attached->calls;
    return factor * static_cast<double>(value) + bias;
}

extern "C" void update(bool fail) {
    ++attached->calls;
    attached->panicked = fail;
}

extern "C" Word fail_word(Word fallback) {
    ++attached->calls;
    attached->panicked = true;
    return fallback;
}

static_assert(std::is_same_v<decltype(checked<zero>), Word (*const)(coil_runtime *)>);
static_assert(std::is_same_v<decltype(checked<scale>),
                             double (*const)(coil_runtime *, float, Word, double)>);
static_assert(std::is_same_v<decltype(checked<update>), void (*const)(coil_runtime *, bool)>);

template<class Call>
static void expect_panic(coil_runtime &rt, Call call) {
    const auto checks = rt.checks;
    const auto calls = rt.calls;
    const bool already_failed = rt.panicked;
    try {
        call();
        assert(false && "a panic must not return a fallback result");
    } catch (const runtime_panic &error) {
        assert(error.runtime == &rt && rt.panicked);
        assert(rt.checks == checks + (already_failed ? 1 : 2));
        assert(rt.calls == calls + (already_failed ? 0 : 1));
    }
}

int main() {
    coil_runtime first, second;
    attached = &first;
    try {
        checked<update>(nullptr, false);
        assert(false && "null runtime accepted");
    } catch (const std::invalid_argument &) {
        assert(first.calls == 0 && first.checks == 0);
    }

    assert(checked<zero>(&first) == 0);
    checked<update>(&first, false);
    assert(checked<scale>(&first, -0.5f, 0x100000001LL, 0.25) == -2147483648.25);
    assert(first.calls == 3 && first.checks == 6);

    expect_panic(first, [&] { checked<fail_word>(&first, 0); });
    // Neither a value export nor one that would clear the panic may run.
    expect_panic(first, [&] { checked<zero>(&first); });
    expect_panic(first, [&] { checked<update>(&first, false); });

    attached = &second;
    assert(checked<zero>(&second) == 0);
    assert(!second.panicked && first.panicked);
    expect_panic(second, [&] { checked<update>(&second, true); });

    // Only the host clears a panic. A nonzero fallback still must throw.
    attached = &first;
    first.panicked = false;
    expect_panic(first, [&] { checked<fail_word>(&first, 42); });
    first.panicked = false;
    checked<update>(&first, false);
    assert(!first.panicked && second.panicked);
    attached = &second;
    expect_panic(second, [&] { checked<scale>(&second, 1.0f, 1, 0); });
}
