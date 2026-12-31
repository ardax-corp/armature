// Build one object with separate imports for guards proved safe and guards
// which must remain. Only the latter reporter is defined by the test host.
#include "typed.h"
#include <cassert>
#include <cstdint>
#include <limits>
using H = std::int64_t;

static constexpr H second_bounds = 200;
static constexpr H site(H bits, H op) { return 0x100000000 + bits * 256 + op; }

#ifdef RANGE_GUARDS_EMIT
#include "armature.h"
#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

struct Program {
    std::vector<H> input{ARM_CHECKED_WIDTHS_HEADER(0, 2)}, bodies;
    std::string names;
    std::vector<size_t> reporters;

    void guard(H op, H lhs, H rhs, H origin, bool safe) {
        bodies.insert(bodies.end(), {ARM_CHECKED, op, lhs, rhs, origin, H(!safe)});
        reporters.push_back(bodies.size() - 1);
    }

    void group(H w, H bits, H max) {
        // High bits on I32 literals do not participate in the proof.
        const H high = bits == 32 ? H{1} << 40 : 0;
        auto function = [&](const char *name, bool safe, H op, std::initializer_list<H> nodes,
                            H lhs, H rhs) {
            names += std::string(name) + std::to_string(bits) + ",";
            ++input[5];
            input.insert(input.end(), {w, 2, w, w});
            H n = nodes.size() / 3; // constants and masks
            bodies.insert(bodies.end(), {1, n + 1});
            bodies.insert(bodies.end(), nodes);
            guard(op, lhs, rhs, site(bits, op), safe);
            bodies.insert(bodies.end(), {ARM_RETURN, n + 2});
        };
        for (bool safe : {true, false}) {
            function(safe ? "sum" : "overflow_sum", safe, ARM_ADD,
                     {ARM_CONST, w, max - safe, ARM_AND, 0, 2,
                      ARM_CONST, w, 1, ARM_AND, 4, 1}, 3, 5);
            function(safe ? "diff" : "overflow_diff", safe, ARM_SUB,
                     {ARM_CONST, w, max, ARM_AND, 2, 0, ARM_AND, 1, 2}, safe ? 3 : 0, 4);
            function(safe ? "prod" : "overflow_prod", safe, ARM_MUL,
                     {ARM_CONST, w, max / 2 + !safe, ARM_AND, 2, 0,
                      ARM_CONST, w, 2, ARM_AND, 1, 4}, 3, 5);
            function(safe ? "left" : "bad_left", safe, ARM_SHL,
                     {ARM_CONST, w, high + bits - safe, ARM_AND, 1, 2}, 0, 3);
            function(safe ? "right" : "bad_right", safe, ARM_ASHR,
                     {ARM_CONST, w, high + bits - safe, ARM_AND, 2, 1}, 0, 3);
            function(safe ? "index_of" : "bad_index", safe, ARM_BOUNDS,
                     {ARM_CONST, w, 255, ARM_AND, 2, 0, ARM_CONST, w, high + 255 + safe}, 3, 4);
            function(safe ? "neg" : "negative_rhs", safe, ARM_SUB,
                     {ARM_CONST, w, max - safe, ARM_AND, 0, 2, ARM_CONST, w, -1}, 3, 4);
            // OR the sign bit to rule out zero, but not -1. The divide
            // still needs a proof its numerator cannot be signed MIN.
            function(safe ? "quotient" : "bad_quotient", safe, ARM_SDIV,
                     {ARM_CONST, w, max, ARM_AND, 2, 0, ARM_CONST, w, ~max, ARM_OR, 1, 4},
                     safe ? 3 : 0, 5);
            function(safe ? "remain" : "bad_remain", safe, ARM_SREM,
                     {ARM_CONST, w, ~max, safe ? ARM_OR : ARM_AND, 2, 1}, 0, 3);
        }
        // The eliminated bounds marker must forward the index, including
        // when the next guard needs it both for its test and its return.
        names += "mixed" + std::to_string(bits) + ",";
        ++input[5];
        input.insert(input.end(), {w, 2, w, w});
        bodies.insert(bodies.end(), {1, 5, ARM_CONST, w, 255, ARM_AND, 2, 0, ARM_CONST, w, 256});
        guard(ARM_BOUNDS, 3, 4, site(bits, ARM_BOUNDS), true);
        guard(ARM_BOUNDS, 5, 1, site(bits, second_bounds), false);
        bodies.insert(bodies.end(), {ARM_RETURN, 6});
    }

    void finish() {
        group(ARM_I32, 32, INT32_MAX);
        group(ARM_I64, 64, INT64_MAX);
        input[3] |= ARM_FEATURE_BOUNDS;
        names += "safe_report,unsafe_report";
        for (int i = 0; i < 2; ++i)
            input.insert(input.end(), {ARM_I64, 2, ARM_I64, ARM_I64});
        for (size_t i : reporters) bodies[i] += input[5];
        input.insert(input.end(), bodies.begin(), bodies.end());
    }
};

int main(int argc, char **argv) {
    assert(argc == 3);
    Program p;
    p.finish();
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    coil_handle h = armature_compile_typed_v1(argv[1], p.names.c_str(), p.input.data(),
                                             p.input.size(), std::atoi(argv[2]));
    assert(h);
    H n = armature_size_v1(h);
    if (n <= 0) {
        std::fprintf(stderr, "%s: %s\n", argv[1], armature_error_v1(h));
        return 1;
    }
    std::vector<unsigned char> bytes(n);
    assert(armature_copy_v1(h, bytes.data(), n) == n && coil_handle_release(h));
    assert(!coil_runtime_panicked(rt));
    coil_runtime_free(rt);
    assert(std::fwrite(bytes.data(), 1, n, stdout) == bytes.size());
}
#else
#include <csetjmp>

static std::jmp_buf resume;
static H expected_reason, expected_site;

extern "C" H unsafe_report(H reason, H origin) {
    assert(reason == expected_reason && origin == expected_site);
    std::longjmp(resume, 1);
}

template<class T>
static void fails(T (*fn)(T, T), H x, H y, H op, H reason) {
    expected_site = site(sizeof(T) * 8, op);
    expected_reason = reason;
    if (!setjmp(resume)) {
        fn(x, y);
        assert(false && "checked operation failed to report");
    }
    expected_reason = expected_site = 0;
}

// Bind each C symbol at its actual argument width.
#define OPERATIONS(X) \
    X(sum) X(overflow_sum) X(diff) X(overflow_diff) X(prod) X(overflow_prod) \
    X(left) X(bad_left) X(right) X(bad_right) X(index_of) X(bad_index) \
    X(neg) X(negative_rhs) X(quotient) X(bad_quotient) X(remain) X(bad_remain) X(mixed)
#define DECLARE(name) \
    extern "C" std::int32_t name##32(std::int32_t, std::int32_t); \
    extern "C" std::int64_t name##64(std::int64_t, std::int64_t);
OPERATIONS(DECLARE)
#undef DECLARE

template<class T>
static void check() {
#define BIND(name) constexpr auto name = [] { \
    if constexpr (sizeof(T) == 4) return name##32; else return name##64; \
}();
    OPERATIONS(BIND)
#undef BIND
#undef OPERATIONS
    constexpr T max = std::numeric_limits<T>::max(), min = std::numeric_limits<T>::min();
    constexpr T bits = sizeof(T) * 8;
    assert(sum(-1, -1) == max && overflow_sum(max - 1, 1) == max);
    fails(overflow_sum, -1, 1, ARM_ADD, 1);
    assert(diff(-1, 0) == max && diff(0, -1) == -max);
    assert(overflow_diff(-1, max) == min);
    fails(overflow_diff, -2, max, ARM_SUB, 1);
    assert(neg(-1, 0) == max && negative_rhs(max - 1, 0) == max);
    fails(negative_rhs, max, 0, ARM_SUB, 1);
    assert(prod(-1, -1) == max - 1 && overflow_prod(-1, 1) == 0);
    fails(overflow_prod, -1, 2, ARM_MUL, 1);
    assert(left(1, -1) == min && right(min, -1) == -1);
    assert(bad_left(7, bits - 1) == 7 && bad_right(-9, bits - 1) == -9);
    fails(bad_left, 1, bits, ARM_SHL, 4);
    fails(bad_right, 1, bits, ARM_ASHR, 4);
    assert(index_of(-1, 0) == 255 && bad_index(254, 0) == 254);
    fails(bad_index, 255, 0, ARM_BOUNDS, 5);
    assert(mixed(-1, 256) == 255 && mixed(257, 2) == 1);
    fails(mixed, -1, 255, second_bounds, 5);
    assert(quotient(-1, -1) == -max && bad_quotient(min + 1, -1) == max);
    fails(bad_quotient, min, -1, ARM_SDIV, 1);
    assert(remain(min, -1) == 0 && bad_remain(max, -1) == max);
    fails(bad_remain, 7, max, ARM_SREM, 2);
}

int main() {
    check<std::int32_t>();
    check<std::int64_t>();
}
#endif
