#ifndef ARMATURE_COIL_PANIC_HPP
#define ARMATURE_COIL_PANIC_HPP

// C++17. Include the program's generated Coil header first.
// Pass the live runtime already attached to this thread as argument zero.
// Catch runtime_panic in native code before returning to any Coil frame.
#include <exception>
#include <stdexcept>
#include <type_traits>

namespace armature::coil {

struct runtime_panic final : std::exception {
    coil_runtime *const runtime;

    explicit runtime_panic(coil_runtime *rt) noexcept : runtime(rt) {}
    const char *what() const noexcept override { return "Coil runtime panicked"; }
};

namespace detail {
template<auto Export>
struct checked_export;

template<class R, class... Args, R (*Export)(Args...)>
struct checked_export<Export> {
    static_assert(Export != nullptr, "a Coil export must be a valid function");

    static R invoke(coil_runtime *rt, Args... args) {
        if (!rt) throw std::invalid_argument("missing Coil runtime");
        if (coil_runtime_panicked(rt)) throw runtime_panic(rt);

        // A Coil panic is contained by the export. Only start native
        // unwinding once that frame has returned. Zero is a valid result.
        if constexpr (std::is_void_v<R>) {
            Export(args...);
            if (coil_runtime_panicked(rt)) throw runtime_panic(rt);
        } else {
            R result = Export(args...);
            if (coil_runtime_panicked(rt)) throw runtime_panic(rt);
            return result;
        }
    }
};
} // namespace detail

// Bind this address to a protected call in an unwind-enabled graph.
// The host retains sole control over clearing the runtime's panic state.
template<auto Export>
inline constexpr auto checked = &detail::checked_export<Export>::invoke;

} // namespace armature::coil
#endif
