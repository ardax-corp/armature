// Exercise guard snapshots on both sides of a by-value pair call. The
// lowered call inserts ABI slot projections, shifting later SSA numbers.
#include <cassert>
#include <cstdint>
using H = std::int64_t;
static constexpr H before = 0x100000001, inside = before + 1, after = inside + 1;

#ifdef PAIR_GUARD_EMIT
#include "armature.h"
#include "typed.h"
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#define PAIR ARM_PAIR(ARM_OWNER, ARM_OWNER)
#define CHECK(op, x, y, site) ARM_CHECKED, op, x, y, site, 4
static H program[] = {
    ARM_GUARD_CLEANUP_HEADER(2, 3, 3),
    PAIR, 4, ARM_OWNER, PAIR, ARM_I64, ARM_I64,
    PAIR, 3, PAIR, ARM_I64, ARM_I64,
    ARM_VOID, 3, ARM_BORROW, ARM_BORROW, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    ARM_I64, 2, ARM_I64, ARM_I64,
    // Retain only ID 0 during the call. Its result reverses the two owners.
    1, 11,
    ARM_FIELD, 1, 0, ARM_FIELD, 1, 1, CHECK(ARM_SUB, 2, 3, before),
    ARM_MAKE_PAIR, 4, 5, ARM_CALL, 1, 3, 7, 2, 3,
    ARM_FIELD, 8, 0, ARM_FIELD, 8, 1, CHECK(ARM_MUL, 6, 3, after),
    ARM_CALL, 2, 3, 9, 10, 11, ARM_CALL, 3, 1, 0,
    ARM_MAKE_PAIR, 9, 10, ARM_RETURN, 14,
    // Transfer back only after a successful check and observation.
    1, 5,
    ARM_FIELD, 0, 0, ARM_FIELD, 0, 1, CHECK(ARM_SDIV, 1, 2, inside),
    ARM_CALL, 2, 3, 3, 4, 5, ARM_MAKE_PAIR, 4, 3, ARM_RETURN, 7,
};

int main(int argc, char **argv) {
    assert(argc == 3);
    program[3] |= ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS |
                  ARM_FEATURE_MANAGED_PAIRS | ARM_FEATURE_PAIR_TRANSFERS;
    const char *names = "pair_guard,reverse_guard,observe_pair,release_ref,report_guard";
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    const H count = sizeof(program) / sizeof(H);
    const int flags = std::atoi(argv[2]);
    assert(program[47] == ARM_CHECKED && program[68] == ARM_CHECKED && program[97] == ARM_CHECKED);
    assert(program[44] == ARM_FIELD && program[53] == ARM_MAKE_PAIR);
    // A guard cannot split an unfinished projection or a pending transfer.
    for (bool packed : {false, true}) {
        std::vector<H> bad(program, program + count);
        H *p = bad.data();
        if (packed) std::rotate(p + 47, p + 53, p + 56);
        else std::rotate(p + 44, p + 47, p + 53);
        coil_handle invalid = armature_compile_typed_v1(argv[1], names, p, count, flags);
        assert(invalid && !armature_size_v1(invalid));
        assert(std::strstr(armature_error_v1(invalid), "unpacked owners"));
        assert(coil_handle_release(invalid));
    }
    const char *rows = "0\t47\t11\t1\tpair.coil\n"
                       "0\t68\t13\t1\tpair.coil\n"
                       "1\t97\t21\t1\tpair.coil\n";
    coil_handle h = flags == 2
        ? armature_compile_typed_v1(argv[1], names, program, count, flags)
        : armature_compile_typed_debug_v1(argv[1], names, program, count, flags, rows);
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
#include <exception>
#include <initializer_list>

struct Pair { H first, second; };
struct Failure { H site, reason; };
extern "C" Pair pair_guard(H, Pair, H, H);

static constexpr H extra = INT64_MIN + 42;
static Pair input;
static H first_value, second_value, throw_at;
static const char *events;

extern "C" void release_ref(H owner) noexcept {
    // Uppercase means this specific frame is being unwound. A guard
    // drops its own owners before reporting, even in a nested call.
    char event = *events++;
    const bool unwinding = event >= 'A' && event <= 'C';
    assert(std::uncaught_exceptions() == int(unwinding));
    if (unwinding) event += 'a' - 'A';
    assert(event >= 'a' && event <= 'c');
    assert(owner == (event == 'a' ? input.first : event == 'b' ? input.second : extra));
}

extern "C" H report_guard(H reason, H site) {
    assert(*events++ == '!' && !std::uncaught_exceptions());
    throw Failure{site, reason};
}

extern "C" void observe_pair(H a, H b, H value) {
    char event = *events++;
    assert(event == 'i' || event == 'o');
    bool inner = event == 'i';
    assert(a == (inner ? input.first : input.second));
    assert(b == (inner ? input.second : input.first));
    assert(value == (inner ? first_value : second_value));
    if (throw_at == (inner ? inside : after)) throw Failure{throw_at, 0};
}

static void run(H x, H y, const char *order, H site = 0, H reason = 0) {
    events = order;
    throw_at = reason ? 0 : site;
    if (site != before && !(site == inside && reason)) first_value = x / y;
    if (!site || (site == after && !reason)) second_value = (x - y) * y;
    try {
        Pair out = pair_guard(extra, input, x, y);
        assert(!site && out.first == input.second && out.second == input.first);
    } catch (Failure f) {
        assert(site && site == f.site && reason == f.reason);
    }
    assert(!*events && !std::uncaught_exceptions());
}

int main() {
    for (Pair pair : {Pair{INT64_MAX, -97}, Pair{extra, extra}}) {
        input = pair;
        run(9, 2, "ioc");
        run(INT64_MIN, 1, "bac!", before, 1);
        run(8, 0, "ba!C", inside, 2);
        run(INT64_MIN, -1, "ba!C", inside, 1);
        run(INT64_MAX, 2, "iabc!", after, 1);
        run(7, 3, "iBAC", inside);
        run(7, 3, "ioABC", after);
        run(-7, 3, "ioc");
    }
}
#endif
