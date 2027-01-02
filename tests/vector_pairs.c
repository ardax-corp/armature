// Run every loop that compares two arrays or copies up to a value packed,
// with and without the promise of readable elements. Compare the result and
// the stored bytes with the unchanged loop and a C reference. Each array
// ends at a protected page of its own, right behind the last element that
// the original loop touches.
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

typedef uint64_t loop(void *, const void *, const void *, uint64_t, uint64_t, uint64_t);
#define ARGS void *d, const void *a, const void *b, uint64_t n, uint64_t k, uint64_t s
#define UNUSED (void)d, (void)a, (void)b, (void)n, (void)k, (void)s

#define ACCESS(name, type)                                                        \
    static inline type get_##name(const void *p, uint64_t i) {                    \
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

#define MISMATCH(name, width)                                                     \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED, (void)put_##width;                                                \
        uint64_t i = 0;                                                           \
        while (i < n && get_##width(a, i) == get_##width(b, i)) ++i;              \
        return i;                                                                 \
    }
MISMATCH(mismatch8, 8)
MISMATCH(mismatch16, 16)
MISMATCH(mismatch32, 32)
MISMATCH(mismatch64, 64)
MISMATCH(mismatch_f64, d)
static uint64_t compare_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; i < n; ++i)
        if (get_8(a, i) != get_8(b, i)) return (uint64_t)get_8(a, i) - get_8(b, i);
    return 0;
}
static uint64_t strings_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0;; ++i) {
        if (!get_8(a, i)) return 0 - i;
        if (get_8(a, i) != get_8(b, i)) return (uint64_t)get_8(a, i) - get_8(b, i) + 1000;
    }
}
static uint64_t neighbors_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    while (i < n && !(get_16(a, i) == (uint32_t)k && get_16(a, i + 1) == 9)) ++i;
    return i;
}
static uint64_t copy_string_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    for (;; ++i) {
        put_8(d, i, get_8(a, i));
        if (!get_8(a, i)) return i;
    }
}
#define COPY(name, width)                                                         \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        uint64_t i = 0;                                                           \
        for (; i < n && get_##width(a, i) != (uint##width##_t)k; ++i)             \
            put_##width(d, i, get_##width(a, i));                                 \
        return i;                                                                 \
    }
COPY(copy_until32, 32)
COPY(copy_until64, 64)
static uint64_t combine_c(ARGS) {
    UNUSED;
    int32_t i = 0;
    for (; i < (int32_t)n && get_8(a, (uint64_t)i); ++i)
        put_8(d, (uint64_t)i, (uint8_t)((get_8(a, (uint64_t)i) ^ get_8(b, (uint64_t)i)) + k));
    return (uint32_t)i;
}
static uint64_t in_place_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    for (; i < n && (int32_t)get_32(d, i) >= 0; ++i) put_32(d, i, get_32(d, i) + (uint32_t)k);
    return i;
}
static uint64_t store_first_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    for (; i < n; ++i) {
        float x = get_f(a, i), old = get_f(d, i);
        put_f(d, i, x + old);
        if (!(x < old)) break;
    }
    return i;
}

#define CHECKED(name, type, width, how, other)                                    \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        uint64_t i = 0;                                                           \
        type x;                                                                   \
        for (; i < n && !__builtin_##how##_overflow((type)get_##width(a, i), (type)(other), &x); ++i) \
            put_##width(d, i, (uint##width##_t)x);                                \
        return i;                                                                 \
    }
CHECKED(add32, int32_t, 32, add, get_32(b, i))
CHECKED(subtract64, int64_t, 64, sub, get_64(b, i))
CHECKED(carry64, uint64_t, 64, add, get_64(b, i))
CHECKED(carry32, uint32_t, 32, add, k)
CHECKED(borrow32, uint32_t, 32, sub, k)
CHECKED(times10, int32_t, 32, mul, 10)

// What the loop does with its second array and the destination.
enum {
    EQUAL = 1,    // stops when b differs from a
    SKIPS = 2,    // leaves b alone when a stops the loop
    STORES = 4,   // stores
    BEFORE = 8,   // stores also for the element that stops
    UPDATES = 16, // reads the destination
    ENDLESS = 32, // has no limit
    NEXT = 64,    // reads element i + 1 of a
    BOTH = 128,   // needs an element of b that passes to stop
};
#define NAN64 0xfff8000000000001
#define EACH 0xbeef12345678f00d
// Name, element size, flags, k, two elements that pass and one that stops.
#define SHAPES(X)                                                                 \
    X(mismatch8, 1, EQUAL, 0, 0, 0x80, 0)                                         \
    X(mismatch16, 2, EQUAL, 0, 0, 0xff00, 0)                                      \
    X(mismatch32, 4, EQUAL, 0, 0, 0x80000000, 0)                                  \
    X(mismatch64, 8, EQUAL, 0, EACH, 1ull << 63, 0)                               \
    X(mismatch_f64, 8, EQUAL, 0, 0, EACH, NAN64)                                  \
    X(compare, 1, EQUAL, 0, 0, 255, 0)                                            \
    X(strings, 1, EQUAL | SKIPS | ENDLESS, 0, 1, 255, 0)                          \
    X(neighbors, 2, NEXT, 7, 7, 8, 7)                                             \
    X(copy_string, 1, STORES | BEFORE | ENDLESS, 0, 1, 255, 0)                    \
    X(copy_until32, 4, STORES, 0x80000001, 1, 0x80000000, 0x80000001)             \
    X(copy_until64, 8, STORES, EACH, EACH ^ 1, EACH ^ 1ull << 63, EACH)           \
    X(combine, 1, STORES | SKIPS, 0x1234, 1, 255, 0)                              \
    X(in_place, 4, STORES | UPDATES, 5, 0, 0x7fffffff, 0x80000000)                \
    X(store_first, 4, STORES | BEFORE | UPDATES, 0, 0x3f000000, 0x80000000, 0x40800000) \
    X(add32, 4, STORES | BOTH, 0, 1, 0x3fffffff, 0x7fffffff)                      \
    X(subtract64, 8, STORES | BOTH, 0, 1, 1ull << 62, 1ull << 63)                 \
    X(carry64, 8, STORES | BOTH, 0, 1, ~0ull >> 1, ~0ull)                         \
    X(carry32, 4, STORES, 16, 0, 0xffffffef, 0xfffffff0)                          \
    X(borrow32, 4, STORES, 0x80000001, 0x80000001, 0xffffffff, 0x80000000)        \
    X(times10, 4, STORES, 0, 214748364, -214748364, 214748365)
#define DECLARE(name, size, flags, k, x, y, p) extern loop name, name##_readable, name##_scalar, name##_marked;
SHAPES(DECLARE)
#define ROW(name, size, flags, k, x, y, p)                                        \
    {#name, {name, name##_readable, name##_scalar, name##_c}, size, flags, k, {x, y}, p, name##_marked},
#define EIGHT(X, n) X(n##0) X(n##1) X(n##2) X(n##3) X(n##4) X(n##5) X(n##6) X(n##7)
#define TENS(X)                                                                   \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) EIGHT(X, 1) X(18) X(19)     \
    EIGHT(X, 2) X(28) X(29) EIGHT(X, 3) X(38) X(39) EIGHT(X, 4) X(48) X(49)       \
    EIGHT(X, 5) X(58) X(59) X(60) X(61) X(62) X(63)
#define DECLARE_RANDOM(n) extern loop random##n, random##n##_readable, random##n##_scalar;
TENS(DECLARE_RANDOM)
#define RANDOM_ROW(n)                                                             \
    {"random" #n, {random##n, random##n##_readable, random##n##_scalar, 0}, 8,    \
     STORES | UPDATES, 0, {0, 0}, 0, 0},

static const struct shape {
    const char *name;
    // Packed, packed with the promise, unchanged, C.
    loop *loops[4];
    unsigned size, flags;
    uint64_t k, pass[2], stop;
    loop *marked;
} cases[] = {SHAPES(ROW) TENS(RANDOM_ROW)};
enum { shapes = sizeof cases / sizeof cases[0] - 64 };

// Emulators are slow, so visit fewer lengths there.
#ifdef __x86_64__
enum { longest = 150, stride = 1 };
#else
enum { longest = 90, stride = 5 };
#endif

// What a marked loop returns from its packed block.
#define MARK 0x5ca1ab1eu

// Three regions of several pages, each followed by a protected one, and a
// copy of the destination.
enum { region = 3 * 65536 };
static unsigned char *ends[3], expected[region], initial[region];
static size_t page;
static uint64_t state = 0x98397e8134ace510ULL;

static uint64_t next(void) {
    state = state * 6364136223846793005ULL + 1;
    return state >> 16 ^ state << 20;
}

static int open_pages(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    page = info.dwPageSize;
#else
    page = (size_t)sysconf(_SC_PAGESIZE);
#endif
    for (unsigned i = 0; i < 3; ++i) {
#ifdef _WIN32
        DWORD old;
        unsigned char *p = VirtualAlloc(0, region + page, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
        if (!p || !VirtualProtect(p + region, page, PAGE_NOACCESS, &old)) return 0;
#else
        unsigned char *p = mmap(0, region + page, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (p == MAP_FAILED || mprotect(p + region, page, PROT_NONE)) return 0;
#endif
        ends[i] = p + region;
    }
    return 1;
}

// Run all versions on the same arrays. Each one starts with the same bytes
// in the region that holds the destination. `bytes` covers what it can store.
static int compare_all(const struct shape *c, unsigned char *d, const unsigned char *a,
                       const unsigned char *b, size_t bytes, uint64_t n, uint64_t k, int readable) {
    uint64_t seed = next() % 8, results[4];
    unsigned char *low = d - 64;
    size_t span = bytes + 64;
    for (unsigned i = 0; i < 3; ++i)
        if (low < ends[i] && low + span > ends[i]) span = (size_t)(ends[i] - low);
    if (c->flags & STORES) memcpy(initial, low, span);
    int failed = 0;
    for (unsigned i = 0; i < 4 && !failed; ++i) {
        if (!c->loops[i] || (i == 1 && !readable)) continue;
        results[i] = c->loops[i](d, a, b, n, k, seed);
        if (!i && c->flags & STORES) memcpy(expected, low, span);
        int differs = c->flags & STORES && memcmp(expected, low, span);
        if (results[i] != results[0] || differs) {
            static const char *const names[] = {"", "promised", "scalar", "reference"};
            printf("%s differs from %s%s: d=-%lld a=-%lld b=-%lld n=%llu k=%llx, results %llx %llx\n",
                   c->name, names[i], differs ? " in memory" : "", (long long)(ends[2] - d),
                   (long long)(ends[0] - a), (long long)(ends[1] - b), (unsigned long long)n,
                   (unsigned long long)k, (unsigned long long)results[0], (unsigned long long)results[i]);
            failed = 1;
        }
        if (c->flags & STORES) memcpy(low, initial, span);
    }
    return failed;
}

// Fill the arrays so that the loop stops at `match`, in one of its ways.
// Return the elements of b that the loop reads.
static unsigned fill(const struct shape *c, unsigned char *d, unsigned char *a, unsigned char *b,
                     unsigned match) {
    unsigned size = c->size;
    for (unsigned i = 0; i < match; ++i) {
        memcpy(a + i * size, &c->pass[next() & 1], size);
        memcpy(b + i * size, c->flags & EQUAL ? a + i * size : (unsigned char *)&c->pass[next() & 1], size);
        memcpy(d + i * size, a + i * size, size);
        // Each element of a is below the destination in this loop.
        if (c->loops[0] == store_first) memcpy(d + i * size, &c->stop, size);
    }
    unsigned char *last = a + match * size;
    memcpy(last, &c->stop, size);
    if (c->flags & NEXT) memset(last + size, 0, size), last[size] = 9;
    if (!(c->flags & EQUAL)) {
        if (c->flags & BOTH) memcpy(b + match * size, &c->pass[next() & 1], size);
        if (c->flags & STORES && c->flags & UPDATES) memcpy(d + match * size, &c->stop, size);
        return match + !(c->flags & SKIPS);
    }
    if (c->flags & SKIPS && next() & 1) return match;
    // One bit differs, unless a NaN differs from itself.
    memcpy(b + match * size, last, size);
    if (c->stop == 0) {
        memcpy(last, &c->pass[1], size);
        memcpy(b + match * size, last, size);
        b[match * size + next() % size] ^= (unsigned char)(1 << next() % 7);
    }
    return match + 1;
}

// Move an array so that `bytes` of it end in front of its protected page.
static unsigned char *at_end(unsigned i, const unsigned char *p, size_t all, size_t bytes) {
    unsigned char *to = ends[i] - bytes;
    memmove(to, p, bytes < all ? bytes : all);
    return to;
}

static int search(const struct shape *c) {
    static unsigned char arrays[3][6000 * 8 + 64];
    unsigned size = c->size;
    for (unsigned round = 0; round < 24 / stride; ++round)
        for (unsigned match = 0; match < longest; match += stride) {
            // Some searches cross several pages.
            unsigned at = round % 8 ? match : match + (unsigned)(next() % 5500);
            unsigned reads = fill(c, arrays[2], arrays[0], arrays[1], at);
            size_t whole = (at + 1) * size, used = whole + (c->flags & NEXT ? size : 0);
            size_t stored = at * size + (c->flags & (BEFORE | UPDATES) ? size : 0);
            // Everything behind the last access is out of reach, at least in
            // the second array and the destination.
            size_t gap = next() & 1 ? next() % 200 / size * size : 0;
            unsigned char *a = at_end(0, arrays[0], used, used + gap);
            unsigned char *b = at_end(1, arrays[1], reads * size, reads * size);
            unsigned char *d = at_end(2, arrays[2], stored, stored);
            static const uint64_t limits[] = {1, 1, 1000, 1u << 29, ~0ull >> 3};
            uint64_t n = at + limits[next() % 5];
            if (c->loops[0] == combine && n > 1u << 30) n = 1u << 30;
            if (compare_all(c, d, a, b, stored, n, c->k, n == at + 1 && used == whole && reads > at &&
                            stored == whole)) return 1;
            // All of it within reach, at any distance from a page, with a
            // limit on either side of the stop.
            a = at_end(0, arrays[0], used, used + next() % 4200 / size * size);
            b = at_end(1, arrays[1], whole, whole + next() % 4200 / size * size);
            d = at_end(2, arrays[2], whole, whole + next() % 4200 / size * size);
            n = next() & 1 || c->flags & ENDLESS ? at + 1 : next() % (at + 2);
            if (compare_all(c, d, a, b, whole, n, c->k, 1)) return 1;
        }
    return 0;
}

// A long loop over separate arrays must pass the guards.
static int reached(const struct shape *c) {
    enum { n = 512 };
    unsigned char *a = ends[0] - 8192, *b = ends[1] - 8192, *d = ends[2] - 8192;
    (void)fill(c, d, a, b, n);
    if (c->marked(d, a, b, n, c->k, 1) == MARK) return 1;
    printf("%s never runs packed\n", c->name);
    return 0;
}

// The destination starts at any distance from a source. The bytes copied so
// far can hide the element that stops, so a limit is necessary.
static int overlap(const struct shape *c, uint64_t (*value)(const struct shape *)) {
    unsigned size = c->size;
    for (int distance = -100; distance <= 100; ++distance) {
#ifndef __x86_64__
        if (distance % (int)size) continue;
#endif
        for (unsigned i = 0; i < 8; ++i) {
            unsigned char *base = ends[2] - 4096 - next() % 4096 / size * size;
            for (unsigned j = 0; j < 2000; j += size) {
                uint64_t v = value(c);
                memcpy(base - 200 / size * size + j, &v, size);
            }
            unsigned n = (unsigned)(next() % longest);
            unsigned char *a = base, *b = base;
            unsigned char *other = ends[1] - 4000;
            memcpy(other, base, 2000);
            if (i & 1) a = other;
            if (i & 2) b = other;
            if (c->flags & ENDLESS) continue;
            if (compare_all(c, base + distance, a, b, 1200, n, c->k, 1)) return 1;
        }
    }
    return 0;
}

static uint64_t named_value(const struct shape *c) {
    return next() % 60 ? c->pass[next() & 1] : c->stop;
}

// Mostly equal elements, so that some of the conditions hold for long.
static const uint64_t values[] = {0, 1, ~0ull, 0x7f7f7f7f7f7f7f7f, 0x8080808080808080,
                                  0x7fc000017ff80001, 0x3f8000003f800000, 0x4000000040000000,
                                  0x0201020102010201, 0x3ff0000000000000};
static uint64_t most;
static uint64_t random_value(const struct shape *c) {
    (void)c;
    return next() % 40 ? most : values[next() % 10];
}

static int random_search(const struct shape *c) {
    for (unsigned i = 0; i < 2000 / stride; ++i) {
        unsigned n = (unsigned)(next() % longest);
        unsigned bytes = 8 * (n + 2);
        unsigned char *arrays[3];
        for (unsigned j = 0; j < 3; ++j) {
            arrays[j] = ends[j] - bytes - (next() & 1 ? next() % 4200 / 8 * 8 : 0);
            most = values[next() % 10];
            for (unsigned m = 0; m < bytes; m += 8) {
                uint64_t v = random_value(c);
                memcpy(arrays[j] + m, &v, 8);
            }
        }
        if (next() & 1) memcpy(arrays[1], arrays[0], bytes);
        uint64_t k = next() & 3 ? values[next() % 10] & (next() & 1 ? ~0ull : 255) : next();
        if (compare_all(c, arrays[2], arrays[0], arrays[1], bytes, n, k, 1)) return 1;
    }
    most = values[next() % 10];
    return overlap(c, random_value);
}

int main(void) {
    if (!open_pages()) return 2;
    int failed = 0;
    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; ++i) {
        const struct shape *c = &cases[i];
        failed += i >= shapes ? random_search(c)
                              : search(c) || !reached(c) || (c->flags & STORES && overlap(c, named_value));
    }
    if (failed) printf("%d loops failed\n", failed);
    return failed != 0;
}
