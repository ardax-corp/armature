// Run every search packed, with and without the promise of readable
// elements, and compare with the unchanged loop and a C reference. Each
// array touches a protected page, and limits can lie far behind it.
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
    }
ACCESS(8, uint8_t)
ACCESS(16, uint16_t)
ACCESS(32, uint32_t)
ACCESS(64, uint64_t)
ACCESS(f, float)
ACCESS(d, double)

static float to_f(uint64_t k) {
    uint32_t bits = (uint32_t)k;
    float f;
    memcpy(&f, &bits, 4);
    return f;
}
static double to_d(uint64_t k) {
    double f;
    memcpy(&f, &k, 8);
    return f;
}

#define FIND(name, width, stop)                                                   \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        uint64_t i = 0;                                                           \
        for (; i < n; ++i) if (stop) break;                                       \
        return i;                                                                 \
    }
FIND(find8, 8, get_8(a, i) == (uint32_t)k)
FIND(find8_signed, 8, (uint32_t)(int8_t)get_8(a, i) == (uint32_t)k)
FIND(find16, 16, get_16(a, i) == (uint32_t)k)
FIND(find32, 32, get_32(a, i) == (uint32_t)k)
FIND(find64, 64, get_64(a, i) == k)
FIND(equal_f32, f, get_f(a, i) == to_f(k))
FIND(less_f32, f, get_f(a, i) < to_f(k))
FIND(not_less_f32, f, !(get_f(a, i) < to_f(k)))
FIND(differs_f64, d, get_d(a, i) != to_d(k))
FIND(above64, 64, (int64_t)get_64(a, i) > (int64_t)k)
FIND(not_above64, 64, get_64(a, i) <= k)
#define PRODUCT(name, type, width, factor)                                        \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        uint64_t i = 0;                                                           \
        type x;                                                                   \
        while (i < n && !__builtin_mul_overflow((type)get_##width(a, i), (type)(factor), &x)) ++i; \
        return i;                                                                 \
    }
PRODUCT(product64, int64_t, 64, 1000)
PRODUCT(product_u64, uint64_t, 64, 7)
PRODUCT(product_u32, uint32_t, 32, 3)
PRODUCT(negated, int32_t, 32, -3)
static uint64_t steps_c(ARGS) {
    UNUSED;
    uint32_t to = (uint32_t)s * 0x20000003u, i = to - (uint32_t)n;
    for (uint64_t at = 0; i != to; ++at, ++i) {
        if (get_16(a, at) == (uint32_t)k) return i;
        if (i == 0x7fffffff) return ~(uint64_t)i;
    }
    return i;
}
static uint64_t length_c(ARGS) {
    UNUSED;
    return strlen(a);
}
static uint64_t countdown_c(ARGS) {
    UNUSED;
    const unsigned char *p = a;
    uint64_t at = n;
    for (; at; --at, p += 4) if (get_32(p, 0) == (uint32_t)k) break;
    return at * 1000 + (uint64_t)(p - (const unsigned char *)a);
}
#define ORDERED(name, value, stop)                                                \
    static uint64_t name##_c(ARGS) {                                              \
        UNUSED;                                                                   \
        for (uint64_t i = 0; i < n; ++i) {                                        \
            uint32_t x = value;                                                   \
            if (stop) return (uint64_t)x << 20 ^ i;                               \
        }                                                                         \
        return n;                                                                 \
    }
ORDERED(above, get_32(a, i), (int32_t)x > (int32_t)k)
ORDERED(below, (uint32_t)(int16_t)get_16(a, i), x < (uint32_t)k)
ORDERED(at_least, get_8(a, i), x >= (uint32_t)k)
static uint64_t letters_c(ARGS) {
    UNUSED;
    for (uint64_t i = 0; i < n; ++i) {
        unsigned x = get_8(a, i);
        if (!x) return i | 4096;
        if (x < 97 || x > 122) return i;
    }
    return n | 4096;
}
static uint64_t plain_c(ARGS) {
    UNUSED;
    int32_t i = (int32_t)k;
    for (; i < (int32_t)n; ++i) if (get_8(a, (uint64_t)i) > 127 || get_8(a, (uint64_t)i) == 9) break;
    return (uint32_t)i;
}
static uint64_t scaled_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    for (; i < n; ++i) {
        double x = get_d(a, i);
        if (x * 3 > to_d(k) || x != x) break;
    }
    return s + i;
}
static uint64_t matches_c(ARGS) {
    UNUSED;
    uint64_t sum = 0;
    for (uint64_t i = 0; i < n; ++i) if (get_16(a, i) == (uint32_t)k) sum += i + 1;
    return sum;
}
static uint64_t checked_c(ARGS) {
    UNUSED;
    uint64_t i = 0;
    for (; (int64_t)i < (int64_t)(n * 2) && s != 5; i += 2) {
        if (i >= k) return ~i;
        if ((int32_t)(get_32(a, i / 2) ^ (uint32_t)k) < 0) break;
    }
    return i;
}

#define F32(x) (x)
#define NAN32 0x7fc00001
#define NAN64 0xfff8000000000001
#define EACH 0xbeef12345678f00d
// Name, element size, k, two elements that pass and two that stop.
#define SHAPES(X)                                                                 \
    X(find8, 1, 0xf1, 0, 0x71, 0xf1, 0xf1)                                        \
    X(find8_signed, 1, 0xfffffff1, 0, 0x71, 0xf1, 0xf1)                           \
    X(find16, 2, 0xbeef, 0xbeee, 0xefbe, 0xbeef, 0xbeef)                          \
    X(find32, 4, 0x80000001, 1, 0x80000000, 0x80000001, 0x80000001)               \
    X(find64, 8, EACH, EACH ^ 1, EACH ^ 1ull << 63, EACH, EACH)                   \
    X(length, 1, 0, 1, 255, 0, 0)                                                 \
    X(countdown, 4, 7, 0, 0x70000, 7, 7)                                          \
    X(above, 4, -5, -5, 0x80000000, -4, 7)                                        \
    X(below, 2, 0xffff8100, 0x8100, 0xffff, 0x80ff, 5)                            \
    X(at_least, 1, 200, 0, 199, 200, 255)                                         \
    X(letters, 1, 0, 'a', 'z', 0, '{')                                            \
    X(plain, 1, 0, 1, 127, 9, 200)                                                \
    X(equal_f32, 4, 0x80000000, NAN32, 0x3f800000, 0, 0x80000000)                 \
    X(less_f32, 4, 0x3f800000, NAN32, 0x3f800000, 0x3f000000, 0xff800000)         \
    X(not_less_f32, 4, 0x3f800000, 0x3f000000, 0x80000000, NAN32, 0x3f800000)     \
    X(differs_f64, 8, 0, 0, 1ull << 63, NAN64, 1)                                 \
    X(scaled, 8, 0x403e000000000000, 0x4024000000000000, 0xfff0000000000000,      \
      0x4025000000000000, NAN64)                                                  \
    X(matches, 2, 3, 2, 0x300, 3, 3)                                              \
    X(checked, 4, 1000, 5, 7, 0x80000000, -1)                                     \
    X(above64, 8, -5, -5, 1ull << 63, -4, ~0ull >> 1)                             \
    X(not_above64, 8, EACH, EACH + 1, ~0ull, EACH, 5)                             \
    X(product64, 8, 0, 9223372036854775, -9223372036854775, 9223372036854776,       \
      -9223372036854776)                                                          \
    X(product_u64, 8, 0, 0, 2635249153387078802, 2635249153387078803, ~0ull)      \
    X(product_u32, 4, 0, 1, 0x55555555, 0x55555556, 0xffffffff)                   \
    X(negated, 4, 0, 715827882, -715827882, 715827883, 0x80000000)                \
    X(steps, 2, 0xbeef, 0xbeee, 0xefbe, 0xbeef, 0xbeef)
#define DECLARE(name, size, k, x, y, p, q) extern loop name, name##_readable, name##_scalar, name##_marked;
SHAPES(DECLARE)
#define ROW(name, size, k, x, y, p, q)                                            \
    {#name, {name, name##_readable, name##_scalar, name##_c}, size, (uint64_t)(k),         \
     {(uint64_t)(x), (uint64_t)(y)}, {(uint64_t)(p), (uint64_t)(q)}, name##_marked},
#define EIGHT(X, n) X(n##0) X(n##1) X(n##2) X(n##3) X(n##4) X(n##5) X(n##6) X(n##7)
#define TENS(X)                                                                   \
    X(0) X(1) X(2) X(3) X(4) X(5) X(6) X(7) X(8) X(9) EIGHT(X, 1) X(18) X(19)     \
    EIGHT(X, 2) X(28) X(29) EIGHT(X, 3) X(38) X(39) EIGHT(X, 4) X(48) X(49)       \
    EIGHT(X, 5) X(58) X(59) X(60) X(61) X(62) X(63)
#define DECLARE_RANDOM(n) extern loop random##n, random##n##_readable, random##n##_scalar;
TENS(DECLARE_RANDOM)
#define RANDOM_ROW(n)                                                             \
    {"random" #n, {random##n, random##n##_readable, random##n##_scalar, 0}, 8, 0, {0, 0}, {0, 0}, 0},

static const struct {
    const char *name;
    // Packed, packed with the promise, unchanged, C.
    loop *loops[4];
    unsigned size;
    uint64_t k, pass[2], stop[2];
    loop *marked;
} cases[] = {SHAPES(ROW) TENS(RANDOM_ROW)};
enum { shapes = sizeof cases / sizeof cases[0] - 64 };

// Emulators are slow, so visit fewer lengths there.
#ifdef __x86_64__
enum { longest = 150, stride = 1 };
#else
enum { longest = 90, stride = 3 };
#endif

// What a marked loop returns from its packed block.
#define MARK 0x5ca1ab1eu

static unsigned char *begin, *end;
static uint64_t state = 0x98397e8134ace510ULL;

static uint64_t next(void) {
    state = state * 6364136223846793005ULL + 1;
    return state >> 16 ^ state << 20;
}

static int open_pages(void) {
#ifdef _WIN32
    SYSTEM_INFO info;
    GetSystemInfo(&info);
    size_t size = info.dwPageSize;
    DWORD old;
    unsigned char *p = VirtualAlloc(0, 4 * size, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p || !VirtualProtect(p, size, PAGE_NOACCESS, &old) ||
        !VirtualProtect(p + 3 * size, size, PAGE_NOACCESS, &old)) return 0;
#else
    size_t size = (size_t)sysconf(_SC_PAGESIZE);
    unsigned char *p = mmap(0, 4 * size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect(p, size, PROT_NONE) || mprotect(p + 3 * size, size, PROT_NONE))
        return 0;
#endif
    begin = p + size;
    end = p + 3 * size;
    return 1;
}

static int compare(unsigned c, const unsigned char *a, uint64_t n, uint64_t k, int readable) {
    uint64_t seed = next() % 8, results[4];
    for (unsigned i = 0; i < 4; ++i) {
        if (!cases[c].loops[i] || (i == 1 && !readable)) continue;
        results[i] = cases[c].loops[i](0, a, 0, n, k, seed);
        if (i && results[i] != results[0]) {
            static const char *const names[] = {"", "promised", "scalar", "reference"};
            printf("%s differs from %s: a=begin+%llu n=%llu k=%llx, results %llx %llx\n",
                   cases[c].name, names[i], (unsigned long long)(a - begin), (unsigned long long)n,
                   (unsigned long long)k, (unsigned long long)results[0],
                   (unsigned long long)results[i]);
            return 1;
        }
    }
    return 0;
}

// One element that stops, at `match`, and elements that pass elsewhere.
// Both sides of the array hold elements that would stop the loop as well.
static int named(unsigned c, unsigned char *a, unsigned count, unsigned match, uint64_t n,
                 int readable) {
    unsigned size = cases[c].size;
    for (unsigned i = 1; i <= 16 / size; ++i) {
        unsigned char *before = a - i * size, *behind = a + (count + i - 1) * size;
        if (before >= begin) memcpy(before, &cases[c].stop[next() & 1], size);
        if (behind + size <= end) memcpy(behind, &cases[c].stop[next() & 1], size);
    }
    for (unsigned i = 0; i < count; ++i) memcpy(a + i * size, &cases[c].pass[next() & 1], size);
    if (match < count) memcpy(a + match * size, &cases[c].stop[next() & 1], size);
    uint64_t k = cases[c].k;
    if (cases[c].loops[0] == plain) k = n ? next() % (match < n ? match + 1 : n) : 0;
    // The second limit lies on either side of the first.
    if (cases[c].loops[0] == checked) k = next() % 3 ? 2 * n : 2 * (next() % (count + 1));
    return compare(c, a, n, k, readable);
}

static int search(unsigned c) {
    unsigned size = cases[c].size;
    int endless = cases[c].loops[0] == length;
    for (unsigned offset = 0; offset < 64; offset += size) {
        // From the first byte of a page, across two pages, and up to the
        // last byte, with a match in every lane of the first groups.
        for (unsigned match = 0; match < longest; match += stride) {
            unsigned count = match + 1 + (unsigned)(next() % 70);
            unsigned char *places[] = {begin + offset, begin + (end - begin) / 2 - 64 + offset,
                                       end - count * size - offset};
            for (unsigned j = 0; j < 3; ++j)
                if (named(c, places[j], count, match, count, 1)) return 1;
            // Everything behind the match is out of reach.
            static const uint64_t limits[] = {1, 1000, 1ull << 30, 1ull << 61, ~0ull >> 2};
            uint64_t n = match + limits[next() % 5];
            // These two use 32 bits of the limit.
            if ((cases[c].loops[0] == plain || cases[c].loops[0] == checked ||
                 cases[c].loops[0] == steps) && n > 1 << 29)
                n = 1 << 29;
            if (cases[c].loops[0] != matches &&
                named(c, end - (match + 1) * size, match + 1, match, n, 0)) return 1;
        }
        for (unsigned n = 0; n < longest && !endless; n += stride)
            for (unsigned j = 0; j < 2; ++j) {
                unsigned char *a = j ? begin + offset : end - n * size;
                if (named(c, a, n, n, n, 1)) return 1;
                // A match just behind the end does not count.
                if (n && named(c, a, n, n - 1, n - 1, 1)) return 1;
            }
    }
    // Misaligned elements and values of k that no narrow element can have.
#ifdef __x86_64__
    for (unsigned i = 0; i < 2000 && !endless; ++i) {
        unsigned n = (unsigned)(next() % 100);
        unsigned char *a = begin + next() % 64;
        for (unsigned j = 0; j < n; ++j) memcpy(a + j * size, &cases[c].pass[next() & 1], size);
        uint64_t k = cases[c].loops[0] == plain ? next() % (n + 1) : next() & 1 ? next() : cases[c].k + 256;
        if (compare(c, a, n, k, 1)) return 1;
    }
#endif
    return 0;
}

// A long search must pass the guards.
static int reached(unsigned c) {
    enum { n = 512 };
    unsigned size = cases[c].size;
    for (unsigned i = 0; i < n; ++i) memcpy(begin + i * size, &cases[c].pass[next() & 1], size);
    uint64_t k = cases[c].loops[0] == plain ? 1 : cases[c].loops[0] == checked ? 2 * n : cases[c].k;
    if (cases[c].marked(0, begin, 0, n, k, 1) == MARK) return 1;
    printf("%s never runs packed\n", cases[c].name);
    return 0;
}

// Mostly equal elements, so that some of the conditions hold for long.
static int random_search(unsigned c) {
    static const uint64_t values[] = {0, 1, ~0ull, 0x7f7f7f7f7f7f7f7f, 0x8080808080808080,
                                      0x7fc000017ff80001, 0x3f8000003f800000, 0x4000000040000000,
                                      0x0201020102010201, 0x3ff0000000000000};
    for (unsigned i = 0; i < 3000 / stride; ++i) {
        unsigned n = (unsigned)(next() % longest);
        unsigned bytes = 8 * (n + 2);
        unsigned char *a = next() & 1 ? end - bytes : begin + next() % 8 * 8;
        uint64_t most = values[next() % 10];
        for (unsigned j = 0; j < bytes; j += 8)
            memcpy(a + j, next() % 40 ? &most : &values[next() % 10], 8);
        uint64_t k = next() & 3 ? values[next() % 10] & (next() & 1 ? ~0ull : 255) : next();
        if (compare(c, a, n, k, 1)) return 1;
    }
    return 0;
}

int main(void) {
    if (!open_pages()) return 2;
    int failed = 0;
    for (unsigned c = 0; c < sizeof cases / sizeof cases[0]; ++c)
        failed += c < shapes ? search(c) || !reached(c) : random_search(c);
    if (failed) printf("%d searches failed\n", failed);
    return failed != 0;
}
