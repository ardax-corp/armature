// Distinct reporter imports make each class of power checks visible in
// the relocation table. The final executable defines only the required one.
#include "typed.h"
#include <cassert>
#include <cstdint>
using H = std::int64_t;
static constexpr H site(H bits, H n) { return 0x100000000 + 100 * bits + n; }

#ifdef POWER_GUARDS_EMIT
#include "armature.h"
#include <cstdio>
#include <cstdlib>
#include <vector>

static constexpr H safe = 24, required = 25;
#define NAMES(b) "zero" #b ",one" #b ",masked" #b ",minimum" #b ",square" #b \
    ",overflow" #b ",negative" #b ",large_square" #b ",positive" #b ",mixed" #b ","
static const char names[] =
    NAMES(32) NAMES(64) "zero128,one128,large128,negative128,unused_power,report_power";

#define SIG(w) w, 2, w, w
#define TEN(w) SIG(w), SIG(w), SIG(w), SIG(w), SIG(w), SIG(w), SIG(w), SIG(w), SIG(w), SIG(w)
#define WIDE ARM_PAIR(ARM_I64, ARM_I64), 2, ARM_I64, ARM_I64
#define POW(x, y, bits, n, reporter) ARM_CHECKED, ARM_IPOW, x, y, site(bits, n), reporter
#define MASKS(w, limit) ARM_CONST, w, 3, ARM_AND, 0, 2, ARM_CONST, w, limit, ARM_AND, 4, 1
#define SQUARE(w, limit) ARM_CONST, w, limit, ARM_AND, 0, 2, ARM_CONST, w, 2
#define LITERALS(w, x, y) ARM_CONST, w, x, ARM_CONST, w, y

// The first five definitions have no possible failure. The parity of
// bits-1 matters because the negative endpoint has one extra magnitude.
#define CASES(w, bits, root, high) \
    1, 2, ARM_CONST, w, high, POW(0, 2, bits, 1, safe), ARM_RETURN, 3, \
    1, 2, ARM_CONST, w, high + 1, POW(0, 2, bits, 2, safe), ARM_RETURN, 3, \
    1, 5, MASKS(w, 15), POW(3, 5, bits, 3, safe), ARM_RETURN, 6, \
    1, 3, LITERALS(w, -2, bits - 1), POW(2, 3, bits, 4, safe), ARM_RETURN, 4, \
    1, 4, SQUARE(w, root), POW(3, 4, bits, 5, safe), ARM_RETURN, 5, \
    1, 5, MASKS(w, bits - 1), POW(3, 5, bits, 6, required), ARM_RETURN, 6, \
    1, 2, ARM_CONST, w, 1, POW(2, 1, bits, 7, required), ARM_RETURN, 3, \
    1, 4, SQUARE(w, root + 1), POW(3, 4, bits, 8, required), ARM_RETURN, 5, \
    1, 3, LITERALS(w, 2, bits - 1), POW(2, 3, bits, 9, required), ARM_RETURN, 4, \
    1, 6, MASKS(w, 15), POW(3, 5, bits, 10, safe), POW(6, 0, bits, 11, required), ARM_RETURN, 7

// Return both halves. A nonzero exponent high word must prevent the
// literal-zero and literal-one shortcuts even when the low word matches.
#define WIDE_CASE(lo, hi, n, reporter) \
    1, 6, ARM_JOIN128, 0, 1, ARM_WIDE_CONST, lo, hi, POW(2, 3, 128, n, reporter), \
    ARM_WORD128, 4, 0, ARM_WORD128, 4, 1, ARM_MAKE_PAIR, 5, 6, ARM_RETURN, 7

static H program[] = {
    ARM_CHECKED_WIDTHS_HEADER(safe, 2),
    TEN(ARM_I32), TEN(ARM_I64), WIDE, WIDE, WIDE, WIDE, SIG(ARM_I64), SIG(ARM_I64),
    CASES(ARM_I32, 32, 46340, 0x100000000LL),
    CASES(ARM_I64, 64, 3037000499LL, 0),
    WIDE_CASE(0, 0, 1, safe), WIDE_CASE(1, 0, 2, safe),
    WIDE_CASE(0, 1, 3, required), WIDE_CASE(1, -1, 4, required),
};

int main(int argc, char **argv) {
    assert(argc == 3);
    program[3] |= ARM_FEATURE_POWER | ARM_FEATURE_PAIRS;
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    coil_handle h = armature_compile_typed_v1(argv[1], names, program,
                                             sizeof(program) / sizeof(H), std::atoi(argv[2]));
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
#include <limits>

static std::jmp_buf resume;
static H expected_reason, expected_site;

extern "C" H report_power(H reason, H origin) {
    assert(reason == expected_reason && origin == expected_site);
    std::longjmp(resume, 1);
}

template<class R, class T>
static void fails(R (*fn)(T, T), H x, H y, H origin, H reason) {
    expected_site = origin;
    expected_reason = reason;
    if (!setjmp(resume)) {
        fn(x, y);
        assert(false && "power failed to report");
    }
    expected_reason = expected_site = 0;
}

#define DECLARE(T, b) \
    extern "C" T zero##b(T, T), one##b(T, T), masked##b(T, T), minimum##b(T, T), \
        square##b(T, T), overflow##b(T, T), negative##b(T, T), large_square##b(T, T), \
        positive##b(T, T), mixed##b(T, T)
DECLARE(std::int32_t, 32);
DECLARE(std::int64_t, 64);

template<class T> using Op = T (*)(T, T);
template<class T>
static void check(Op<T> zero, Op<T> one, Op<T> masked, Op<T> minimum, Op<T> square,
                  Op<T> overflow, Op<T> negative, Op<T> large_square, Op<T> positive, Op<T> mixed) {
    constexpr H bits = sizeof(T) * 8;
    constexpr T min = std::numeric_limits<T>::min(), max = std::numeric_limits<T>::max();
    constexpr H root = bits == 32 ? 46340 : 3037000499LL;
    assert(zero(0, 0) == 1 && zero(min, 0) == 1);
    assert(one(min, 0) == min && one(max, 0) == max);
    assert(minimum(0, 0) == min && square(-1, 0) == root * root);
    assert(masked(-1, -1) == 14348907 && masked(0, 16) == 1);
    assert(overflow(2, bits - 2) == max / 2 + 1);
    fails(overflow, 2, -1, site(bits, 6), 1);
    assert(negative(0, max) == 1);
    fails(negative, 0, -1, site(bits, 7), 3);
    assert(large_square(0, 0) == 0);
    fails(large_square, -1, 0, site(bits, 8), 1);
    fails(positive, 0, 0, site(bits, 9), 1);
    // The original x survives the masked loop and becomes the next exponent.
    assert(mixed(3, 2) == 729 && mixed(4, 3) == 0);
    fails(mixed, -1, -1, site(bits, 11), 3);
    fails(mixed, 31, 2, site(bits, 11), 1);
}

struct Words { H low, high; };
extern "C" Words zero128(H, H), one128(H, H), large128(H, H), negative128(H, H);

int main() {
    check(zero32, one32, masked32, minimum32, square32, overflow32, negative32,
          large_square32, positive32, mixed32);
    check(zero64, one64, masked64, minimum64, square64, overflow64, negative64,
          large_square64, positive64, mixed64);
    Words a = zero128(0, INT64_MIN), b = one128(INT64_MAX, INT64_MIN), c = large128(0, 0);
    assert(a.low == 1 && a.high == 0);
    assert(b.low == INT64_MAX && b.high == INT64_MIN);
    assert(c.low == 0 && c.high == 0);
    fails(large128, 2, 0, site(128, 3), 1);
    fails(negative128, 1, 0, site(128, 4), 3);
}
#endif
