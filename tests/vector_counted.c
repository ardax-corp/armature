// Run every loop vectorized, unchanged and as a C reference. The buffers
// overlap in both directions and can end at a protected page.
#define _GNU_SOURCE
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#else
#include <sys/mman.h>
#include <unistd.h>
#endif
#ifdef __clang__
// Keep the rounding of each multiplication in the references.
#pragma STDC FP_CONTRACT OFF
#endif

typedef uint64_t loop(void *, const void *, const void *, uint64_t, uint64_t, uint64_t);
#define ARGS void *d, const void *a, const void *b, uint64_t n, uint64_t k, uint64_t s
#define UNUSED (void)d, (void)a, (void)b, (void)n, (void)k, (void)s

// Unaligned access through memcpy. Each loop reads before it writes.
#define ACCESS(name, type)                                                        \
    static type get_##name(const void *p, uint64_t i) {                           \
        type v;                                                                   \
        memcpy(&v, (const char *)p + i * sizeof v, sizeof v);                     \
        return v;                                                                 \
    }                                                                             \
    static inline void put_##name(void *p, uint64_t i, type v) {                  \
        memcpy((char *)p + i * sizeof v, &v, sizeof v);                           \
    }
ACCESS(8, uint8_t)
ACCESS(16, uint16_t)
ACCESS(32, uint32_t)
ACCESS(64, uint64_t)
ACCESS(f, float)
ACCESS(d, double)

#define MAP(name, width, value)                                                   \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        for (uint64_t i = 0; i < n; ++i) put_##width(d, i, value);                \
        return n;                                                                 \
    }
MAP(scale32, 32, get_32(a, i) * (uint32_t)k + get_32(b, i))
MAP(scale64, 64, get_64(a, i) * k + get_64(b, i))
MAP(folded32, 32, (get_32(a, i) >> 9) + (get_32(a, i) << 7 ^ (uint32_t)((int32_t)get_32(b, i) >> 3)))
MAP(folded64, 64, (get_64(a, i) >> 9) + (get_64(a, i) << 7 ^ (uint64_t)((int64_t)get_64(b, i) >> 3)))
MAP(varied32, 32, get_32(a, i) >> (get_32(b, i) & 31))
MAP(varied64, 64, get_64(a, i) >> (get_64(b, i) & 63))
MAP(cipher, 8, get_8(a, i) ^ get_8(b, i) ^ (uint8_t)k)
MAP(upper, 8, get_8(a, i) - (get_8(a, i) >= 97 && get_8(a, i) <= 122 ? 32 : 0))
#define upper_signed_c upper_c
MAP(halves, 16, (uint16_t)(((get_16(a, i) >> 4) + get_16(b, i) * 5) << 2))
MAP(marks, 8, (uint32_t)(int8_t)get_8(a, i) == (uint32_t)k)
MAP(fill, 16, (uint16_t)k)

static uint64_t saxpy_c(ARGS) {
    UNUSED;
    uint32_t bits = (uint32_t)k;
    float f;
    memcpy(&f, &bits, 4);
    for (uint64_t i = 0; i < n; ++i) put_f(d, i, get_f(a, i) * f + get_f(d, i));
    return bits;
}
static uint64_t pointers_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; i < n; ++i) put_d(d, i, (get_d(a, i) - 0.5) / get_d(b, i));
    return s;
}
static uint64_t checked_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; (int64_t)i < (int64_t)n; ++i) {
        if (i >= k) return i;
        put_32(d, i, (get_32(a, i) ^ 7) - 3);
    }
    return 1000;
}
static uint64_t signed_index_c(ARGS) {
    UNUSED;
    int32_t i = (int32_t)k;
    for (; i < (int32_t)n; ++i)
        put_32(d, (uint64_t)i, get_32(a, (uint64_t)i) - get_32(b, (uint64_t)i));
    return (uint32_t)i;
}
static uint64_t unsigned_index_c(ARGS) {
    UNUSED;
    uint32_t i = (uint32_t)k;
    for (; i != (uint32_t)n; ++i) put_32(d, i, get_32(a, i) - get_32(b, i));
    return i;
}
#define FOLD(name, type, step)                                                    \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        type t = (type)s;                                                         \
        for (uint64_t i = 0; i < n; ++i) step;                                    \
        return t;                                                                 \
    }
FOLD(dot32, uint32_t, t += get_32(a, i) * get_32(b, i))
FOLD(dot64, uint64_t, t += get_64(a, i) * get_64(b, i))
#define SIGNED(x) ((int32_t)(x))
#define PICK(better) { uint32_t x = get_32(a, i); if (better) t = x; }
FOLD(min_signed, uint32_t, PICK(SIGNED(x) < SIGNED(t)))
FOLD(max_signed, uint32_t, PICK(SIGNED(x) > SIGNED(t)))
FOLD(min_unsigned, uint32_t, PICK(x < t))
FOLD(max_unsigned, uint32_t, PICK(x > t))
FOLD(count, uint32_t, t += get_32(a, i) == (uint32_t)k)
FOLD(conditional_sum, uint64_t,
     { uint64_t x = get_64(a, i); if ((int64_t)x > 0) t += x; t -= get_64(b, i); })
FOLD(bottom, uint64_t, t ^= get_64(a, i) + k)
static uint64_t several_c(ARGS) {
    UNUSED;
    uint32_t t = (uint32_t)s;
    for (uint64_t i = 0; i < n; ++i) {
        uint32_t x = get_32(a, i);
        put_32(d, i, x + get_32(b, i));
        put_32((void *)b, i, x - 1);
        t += get_32(b, i);
    }
    return t;
}
static uint64_t stencil_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    for (; i + 2 < n; ++i)
        put_32(d, i, get_32(a, i) + 2 * get_32(a, i + 1) + get_32(a, i + 2));
    return i;
}
static uint64_t rows_c(ARGS) {
    UNUSED;
    uint32_t t = (uint32_t)s;
    for (uint64_t row = 0; row < 3; ++row)
        for (uint64_t i = row * (n / 3); i < (row + 1) * (n / 3); ++i) {
            uint32_t x = get_32(a, i) * (uint32_t)row;
            put_32(d, i, x);
            t ^= x;
        }
    return t;
}

static uint64_t split_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; i < n; ++i) {
        uint32_t x = get_32(a, i);
        put_32(d, i, x);
        put_32((void *)b, i, x + 1);
    }
    return n;
}
static uint64_t wrapping_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    uint32_t x = (uint32_t)k - 20;
    for (; i < n && k != 3 && x >= 5; ++i, ++x) put_32(d, i, get_32(a, i) + (uint32_t)k - 20);
    return i;
}
static uint64_t twice_c(ARGS) {
    UNUSED;
    int32_t t = (int32_t)s;
    for (uint64_t i = 0; i < n; ++i) put_32(d, i, get_32(a, i) + (uint32_t)k);
    for (uint64_t i = 0; i < n; ++i)
        if (SIGNED(get_32(d, i)) < t) t = SIGNED(get_32(d, i));
    return (uint32_t)t;
}
MAP(blend, 8, (uint8_t)((get_8(a, i) * (uint32_t)k + get_8(b, i) * (256 - (uint32_t)k)) >> 8))
MAP(blend_literal, 8, (uint8_t)((get_8(a, i) * 77 + get_8(b, i) * 179) >> 8))
MAP(masked7, 8, (uint8_t)(((get_8(a, i) * get_8(b, i) & 8191) * 16 + 5) >> 7))
MAP(masked9, 8, (uint8_t)(((get_8(a, i) * get_8(b, i) & 8191) * 16 + 5) >> 9))
MAP(blur, 8, (uint8_t)((get_8(a, i - 1) + 2 * get_8(a, i) + get_8(a, i + 1) + 2) >> 2))

static uint16_t saturated(int32_t x) {
    return (uint16_t)(x > 32767 ? 32767 : x < -32768 ? -32768 : x);
}
MAP(saturate, 16, saturated((int16_t)get_16(a, i) + (int16_t)get_16(b, i)))

// Totals that are wider than the elements.
#define TOTAL(name, type, value)                                                  \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        type t = (type)s;                                                         \
        for (uint64_t i = 0; i < n; ++i) t += (type)(value);                      \
        return t;                                                                 \
    }
TOTAL(sum_u8_64, uint64_t, get_8(a, i))
TOTAL(sum_s8_64, uint64_t, (int8_t)get_8(a, i))
TOTAL(sum_u8_32, uint32_t, get_8(a, i))
TOTAL(sum_s8_32, uint32_t, (int8_t)get_8(a, i))
TOTAL(sum_u16_64, uint64_t, get_16(a, i))
TOTAL(sum_s16_64, uint64_t, (int16_t)get_16(a, i))
TOTAL(sum_u16_32, uint32_t, get_16(a, i))
TOTAL(sum_s16_32, uint32_t, (int16_t)get_16(a, i))
TOTAL(sum_u32_64, uint64_t, -(uint64_t)get_32(a, i))
TOTAL(sum_s32_64, uint64_t, -(int64_t)SIGNED(get_32(a, i)))
TOTAL(gap_sum, uint64_t, SIGNED(get_32(a, i) - get_32(b, i)))
TOTAL(matches, uint64_t, get_8(a, i) == (uint8_t)k)
TOTAL(keyed_sum, uint64_t, (get_32(a, i) & 255) == (uint32_t)k ? get_32(a, i) & 0xfffff : 0)
TOTAL(larger_bytes, uint64_t, get_8(a, i) > get_8(b, i) ? get_8(a, i) : 0)
TOTAL(distance, uint64_t, get_8(a, i) > get_8(b, i) ? get_8(a, i) - get_8(b, i) : get_8(b, i) - get_8(a, i))
TOTAL(dot_s8_32, uint32_t, (int8_t)get_8(a, i) * (int8_t)get_8(b, i))
TOTAL(dot_s8_64, uint64_t, (int8_t)get_8(a, i) * (int8_t)get_8(b, i))
TOTAL(dot_s16_32, uint32_t, (int16_t)get_16(a, i) * (int16_t)get_16(b, i))
TOTAL(dot_s16_64, uint64_t, (int16_t)get_16(a, i) * (int16_t)get_16(b, i))
TOTAL(dot_s32_64, uint64_t, (int64_t)SIGNED(get_32(a, i)) * SIGNED(get_32(b, i)))

#define CHECKED(name, total, type, how, value)                                    \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        total t = (total)s;                                                       \
        for (uint64_t i = 0; i < n; ++i)                                          \
            if (__builtin_##how##_overflow(t, (type)(value), &t)) return ~i;      \
        return (uint64_t)t;                                                       \
    }
CHECKED(checked_s32_64, int64_t, int64_t, add, SIGNED(get_32(a, i)))
CHECKED(checked_u8_64, uint64_t, uint64_t, add, get_8(a, i))
CHECKED(checked_s8_64, int64_t, int64_t, sub, (int8_t)get_8(a, i))
static uint64_t checked_u16_32_c(ARGS) {
    UNUSED;
    int32_t t = (int32_t)(uint32_t)s;
    for (uint64_t i = 0; i < n; ++i)
        if (__builtin_add_overflow(t, (int32_t)get_16(a, i), &t)) return ~i;
    return (uint32_t)t;
}
CHECKED(carried_u16_32, uint32_t, uint32_t, add, get_16(a, i))
#define STEPPED(name, total, more)                                                \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        total t = (total)s;                                                       \
        for (uint64_t i = 0; i < n; ++i)                                          \
            if (__builtin_add_overflow((total)(t + get_16(a, i) + 2), (total)(more), &t)) return ~i; \
        return t;                                                                 \
    }
STEPPED(stepped32, uint32_t, 1)
STEPPED(stepped64, uint64_t, 1)
STEPPED(carries32, uint32_t, -1)
STEPPED(carries64, uint64_t, -1)
// The test after the store leaves in iteration `last`.
#define WRAPPED(name, last)                                                       \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        for (uint64_t i = 0; i < n; ++i) {                                        \
            put_64(d, i, get_64(a, i) + k);                                       \
            if (i == (last)) return i;                                            \
        }                                                                         \
        return n;                                                                 \
    }
WRAPPED(wrapped_carry, 1)
WRAPPED(wrapped_sign, 1)
WRAPPED(wrapped_limit, 8)
static uint64_t balance_c(ARGS) {
    UNUSED;
    int64_t t = (int64_t)s;
    for (uint64_t i = 0; i < n; ++i)
        if (__builtin_add_overflow(t, (int64_t)SIGNED(get_32(a, i)), &t) ||
            __builtin_sub_overflow(t, (int64_t)get_32(b, i), &t)) return ~i;
    return (uint64_t)t;
}
static uint64_t part_c(ARGS) {
    UNUSED;
    int32_t t = (int32_t)(uint32_t)s, more;
    for (uint64_t i = 0; i < n; ++i) {
        int16_t x = (int16_t)get_16(a, i);
        if (__builtin_add_overflow(t, (int32_t)x, &more)) return ~i;
        if (x < (int32_t)(uint32_t)k) t = more;
    }
    return (uint32_t)t;
}
static uint64_t indexed_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; i < n; ++i) put_64(d, i, get_64(a, i) + k);
    return n;
}

static uint64_t top_byte_c(ARGS) {
    UNUSED;
    int32_t t = (int32_t)s;
    for (uint64_t i = 0; i < n; ++i)
        if (get_8(a, i) > t) t = get_8(a, i);
    return (uint32_t)t;
}
static uint64_t copy_sum_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; i < n; ++i) {
        uint8_t x = get_8(a, i);
        put_8(d, i, x);
        s += (uint64_t)(int8_t)x;
    }
    return s;
}

// Name, element size and whether the elements are floating-point values.
#define SHAPES(X)                                                                 \
    X(scale32, 4, 0) X(scale64, 8, 0) X(saxpy, 4, 1) X(pointers, 8, 1)            \
    X(checked, 4, 0) X(signed_index, 4, 0) X(unsigned_index, 4, 0)                \
    X(cipher, 1, 0) X(upper, 1, 0) X(upper_signed, 1, 0) X(halves, 2, 0) X(marks, 1, 0)         \
    X(dot32, 4, 0) X(dot64, 8, 0) X(min_signed, 4, 0) X(max_signed, 4, 0)         \
    X(min_unsigned, 4, 0) X(max_unsigned, 4, 0) X(count, 4, 0)                    \
    X(conditional_sum, 8, 0) X(bottom, 8, 0) X(several, 4, 0) X(fill, 2, 0)       \
    X(stencil, 4, 0) X(rows, 4, 0) X(split, 4, 0) X(wrapping, 4, 0)            \
    X(twice, 4, 0) X(folded32, 4, 0) X(folded64, 8, 0) X(varied32, 4, 0) X(varied64, 8, 0) \
    X(sum_u8_64, 1, 0) X(sum_s8_64, 1, 0) X(sum_u8_32, 1, 0) X(sum_s8_32, 1, 0)   \
    X(sum_u16_64, 2, 0) X(sum_s16_64, 2, 0) X(sum_u16_32, 2, 0) X(sum_s16_32, 2, 0) \
    X(sum_u32_64, 4, 0) X(sum_s32_64, 4, 0) X(gap_sum, 4, 0) X(matches, 1, 0)     \
    X(larger_bytes, 1, 0) X(distance, 1, 0) X(dot_s8_32, 1, 0) X(dot_s8_64, 1, 0) \
    X(dot_s16_32, 2, 0) X(dot_s16_64, 2, 0) X(dot_s32_64, 4, 0) X(top_byte, 1, 0) \
    X(copy_sum, 1, 0) X(blend, 1, 0) X(blend_literal, 1, 0) X(blur, 1, 2) X(saturate, 2, 0) \
    X(masked7, 1, 0) X(masked9, 1, 0)                                             \
    X(checked_s32_64, 4, 0) X(checked_u8_64, 1, 0) X(checked_s8_64, 1, 0)         \
    X(checked_u16_32, 2, 0) X(carried_u16_32, 2, 0) X(balance, 4, 0) X(part, 2, 0) \
    X(stepped32, 2, 0) X(stepped64, 2, 0) X(indexed, 8, 0) X(keyed_sum, 4, 0)
#define DECLARE(name, size, fp) extern loop name, name##_scalar, name##_marked;
SHAPES(DECLARE)
#define ROW(name, size, fp) {#name, name, name##_scalar, name##_c, name##_marked, size, fp},
#define EIGHT(X, n) X(n##0) X(n##1) X(n##2) X(n##3) X(n##4) X(n##5) X(n##6) X(n##7)
#define TENS(X)                                                                   \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) EIGHT(X, 1) X(18) X(19)     \
    EIGHT(X, 2) X(28) X(29) EIGHT(X, 3) X(38) X(39) EIGHT(X, 4) X(48) X(49)       \
    EIGHT(X, 5) X(58) X(59) X(60) X(61) X(62) X(63)
#define DECLARE_RANDOM(n) extern loop random##n, random##n##_scalar;
TENS(DECLARE_RANDOM)
#define RANDOM_ROW(n) {"random" #n, random##n, random##n##_scalar, 0, 0, 8, 2},

// Loops that may stay scalar or never run packed, with their reference.
#define OTHERS(X)                                                                 \
    X(carries32, carries32, 2) X(carries32_swapped, carries32, 2)                 \
    X(carries64, carries64, 2) X(carries64_swapped, carries64, 2)                 \
    X(wrapped_carry, wrapped_carry, 8) X(wrapped_sign, wrapped_sign, 8)           \
    X(wrapped_limit, wrapped_limit, 8)
#define DECLARE_OTHER(name, same, size) extern loop name, name##_scalar;
OTHERS(DECLARE_OTHER)
#define OTHER_ROW(name, same, size) {#name, name, name##_scalar, same##_c, 0, size, 0},

static const struct {
    const char *name;
    loop *packed, *scalar, *reference, *marked;
    unsigned size, kind;
} cases[] = {SHAPES(ROW) OTHERS(OTHER_ROW) TENS(RANDOM_ROW)};

// Other hosts and emulators may not allow unaligned elements.
#ifdef __x86_64__
#define STEP 1
#else
#define STEP 4
#endif

// What a marked loop returns from its packed block.
#define MARK 0x5ca1ab1eu

enum { bytes = 4096, longest = STEP == 1 ? 70 : 40 };
static unsigned char input[bytes];
static uint64_t state = 0x98397e8134ace510ULL;

static uint64_t next(void) {
    state = state * 6364136223846793005ULL + 1;
    return state >> 16 ^ state << 20;
}

static unsigned char *page(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    size_t size = info.dwPageSize;
    DWORD old;
    unsigned char *p = VirtualAlloc(0, 2 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (size < bytes || !p || !VirtualProtect(p + size, size, PAGE_NOACCESS, &old)) return 0;
#else
    long size = sysconf(_SC_PAGESIZE);
    if (size < bytes) return 0;
    unsigned char *p = mmap(0, 2 * size, PROT_READ | PROT_WRITE,
                            MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect(p + size, size, PROT_NONE)) return 0;
#endif
    return p + size - bytes;
}

// Small values make equal elements, letters and failed tests common.
static void fill_input(unsigned kind, unsigned size) {
    unsigned mode = next() % 4;
    // Bytes, halves and words at the ends of their range.
    const uint32_t ends[] = {0xffffffff, 0x80808080, 0x80008000, 0x7fffffff, 0x80000000, 0x7f7f7f7f};
    for (unsigned i = 0; i < bytes / 4; ++i) {
        uint64_t x = next();
        if (kind == 1 && size == 4) {
            float f = (float)(int)(x % 2001 - 1000) / 8;
            memcpy(input + 4 * i, &f, 4);
        } else if (kind == 1) {
            double f = (double)((int)(x % 2001) - 1000) / 8;
            if (i % 2) memcpy(input + 4 * (i - 1), &f, 8);
        } else {
            uint32_t v = mode == 0 ? (uint32_t)x : mode == 1 ? x % 5 : mode == 2 ? x & 0x7f7f7f7f : ends[x % 8 ? i / 512 * 2 % 6 : x / 8 % 6];
            memcpy(input + 4 * i, &v, 4);
        }
    }
}

static unsigned char *images[3];

// Any total, also one that is a few elements away from the range of a
// checked total, or from the values for which the packed loop runs.
static uint64_t total(uint64_t n) {
    static const uint64_t edges[] = {1ull << 63, 1ull << 62, 3ull << 62, 0, 1u << 31, 1u << 30, 3u << 30};
    uint64_t x = next();
    if (x & 3) return x >> 2 | x << 62;
    unsigned i = (unsigned)(next() % 7);
    uint64_t most = 1 + n / 2 * (i < 4 ? 1ull << 32 : 1 << 16);
    return edges[i] + next() % most - (next() & 1 ? most : 0);
}

static int compare(unsigned c, unsigned d, unsigned a, unsigned b, uint64_t n, uint64_t k) {
    uint64_t seed = total(n), results[3];
    loop *loops[3] = {cases[c].packed, cases[c].scalar, cases[c].reference};
    for (unsigned i = 0; i < 3; ++i) {
        if (!loops[i]) continue;
        unsigned char *p = images[i];
        memcpy(p, input, bytes);
        results[i] = loops[i](p + d, p + a, p + b, n, k, seed);
        if (i && (results[i] != results[0] || memcmp(p, images[0], bytes))) {
            unsigned at = 0;
            while (at < bytes && p[at] == images[0][at]) ++at;
            printf("%s differs from %s: d=%u a=%u b=%u n=%llu k=%llx, results %llx %llx, byte %u\n",
                   cases[c].name, i == 1 ? "scalar" : "reference", d, a, b,
                   (unsigned long long)n, (unsigned long long)k,
                   (unsigned long long)results[0], (unsigned long long)results[i], at);
            return 1;
        }
    }
    return 0;
}

// A total of I32 stays in range for some thousand halves only.
static int long_total(loop *packed, loop *reference) {
    enum { count = 80000 };
    static uint16_t halves[count];
    memset(halves, 0xff, sizeof halves);
    for (unsigned i = 0; i < 9; ++i) {
        uint64_t n = count / 8 * i, x = packed(0, halves, 0, n, 0, i), y = reference(0, halves, 0, n, 0, i);
        if (x != y) {
            printf("long total of %llu elements, results %llx %llx\n", (unsigned long long)n,
                   (unsigned long long)x, (unsigned long long)y);
            return 1;
        }
    }
    return 0;
}

int main(void) {
    for (unsigned i = 0; i < 3; ++i)
        if (!(images[i] = page())) return 2;
    int failed = long_total(checked_u16_32, checked_u16_32_c) + long_total(carried_u16_32, carried_u16_32_c);
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; ++c) {
        unsigned size = cases[c].size, margin = cases[c].kind == 2 ? 2 * size : 0, bad = 0;
        for (unsigned n = 0; n <= longest && !bad; ++n) {
            unsigned span = n * size + margin;
            // Every buffer in turn ends at the protected page.
            const unsigned last = bytes - span;
            const unsigned places[3][3] = {{last, 1024, 2048}, {1024, last, 2048}, {1024, 2048, last}};
            const uint64_t scales[] = {0, 3, n / 2, n, n + 1, next() & 127, next()};
            for (unsigned j = 0; j < 7 && !bad; ++j) {
                uint64_t k = scales[j];
                // These two start at k, which must not pass the end.
                if (cases[c].packed == signed_index || cases[c].packed == unsigned_index)
                    k = k > n ? n : k;
                fill_input(cases[c].kind, size);
                for (unsigned i = 0; i < 3; ++i)
                    bad |= compare(c, places[i][0], places[i][1], places[i][2], n, k);
                // Shift each pair of buffers through all nearby distances.
                int shift = (int)(next() % 11 - 5) * (int)size;
                for (int distance = -20; distance <= 20 && !bad; distance += STEP) {
                    bad |= compare(c, 2000 + distance, 2000, 1000, n, k);
                    bad |= compare(c, 2000 + distance, 1000, 2000, n, k);
                    bad |= compare(c, 2000, 2000 + shift, 2000 + distance, n, k);
                }
            }
        }
        // A long loop with harmless arguments must pass the guards.
        uint64_t k = cases[c].packed == signed_index || cases[c].packed == unsigned_index ? 7 : 107;
        if (cases[c].marked && !bad) {
            unsigned char *p = images[0];
            if (cases[c].marked(p + 64, p + 1408, p + 2752, 120, k, 1) != MARK) {
                printf("%s never runs packed\n", cases[c].name);
                bad = 1;
            }
        }
        failed += bad;
    }
    if (failed) printf("%d loops failed\n", failed);
    return failed != 0;
}
