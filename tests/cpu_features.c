// Compare functions from testing/cpu_features.coil with C, once compiled for
// the baseline and once with optional instructions. The references avoid
// builtins so that no compiler flag changes what they mean. The helpers below
// need only the syscall function, because a guest C library can itself use
// instructions which the emulated CPU lacks.
#if defined(_WIN32)
#include "windows_jit.h"
#elif defined(__APPLE__)
#include "macos_jit.h"
#else
#include "linux_jit.h"
#include <sys/syscall.h>
#include <unistd.h>
#endif
#ifdef ATOMICS
#include <pthread.h>
#endif
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static void put(const char *text) {
#ifdef __linux__
    size_t n = 0;
    while (text[n]) n++;
    syscall(SYS_write, 1L, text, n);
#else
    fputs(text, stdout);
#endif
}

static void hex(uint64_t x) {
    char text[19] = "0x";
    for (int i = 0; i < 16; i++) text[2 + i] = "0123456789abcdef"[x >> (60 - 4 * i) & 15];
    text[18] = 0;
    put(text);
}

static int64_t number(const char *text) {
    int64_t x = 0;
    if (*text == '-') return -1;
    while (*text) x = x * 10 + (*text++ - '0');
    return x;
}

#define MASK(w) (w - 1)
#define REFERENCES(w, U, S)                                                          \
    static U swap##w(U x, U y) {                                                     \
        U r = 0;                                                                     \
        (void)y;                                                                     \
        for (int i = 0; i < w; i += 8) r = (U)(r << 8 | (x >> i & 255));             \
        return r;                                                                    \
    }                                                                                \
    static U popcount##w(U x, U y) {                                                 \
        U r = 0;                                                                     \
        (void)y;                                                                     \
        for (int i = 0; i < w; i++) r += x >> i & 1;                                 \
        return r;                                                                    \
    }                                                                                \
    static U clz##w(U x, U y) {                                                      \
        U r = 0;                                                                     \
        (void)y;                                                                     \
        while (r < w && !(x >> (w - 1 - r) & 1)) r++;                                \
        return r;                                                                    \
    }                                                                                \
    static U ctz##w(U x, U y) {                                                      \
        U r = 0;                                                                     \
        (void)y;                                                                     \
        while (r < w && !(x >> r & 1)) r++;                                          \
        return r;                                                                    \
    }                                                                                \
    static U shl##w(U x, U y) { return x << (y & MASK(w)); }                         \
    static U shru##w(U x, U y) { return x >> (y & MASK(w)); }                        \
    static U shrs##w(U x, U y) { return (U)((S)x >> (y & MASK(w))); }                \
    static U rotl##w(U x, U y) {                                                     \
        for (y &= MASK(w); y; y--) x = x << 1 | x >> (w - 1);                        \
        return x;                                                                    \
    }                                                                                \
    static U rotr##w(U x, U y) { return rotl##w(x, (U)0 - y); }                      \
    static U rotl13_##w(U x, U y) { (void)y; return rotl##w(x, 13); }                \
    static U rotr13_##w(U x, U y) { (void)y; return rotr##w(x, 13); }                \
    static U andnot##w(U x, U y) { return x & ~y; }                                  \
    static U mins##w(U x, U y) { return (S)x < (S)y ? x : y; }                       \
    static U maxs##w(U x, U y) { return (S)x < (S)y ? y : x; }                       \
    static U minu##w(U x, U y) { return x < y ? x : y; }                             \
    static U maxu##w(U x, U y) { return x < y ? y : x; }
REFERENCES(32, uint32_t, int32_t)
REFERENCES(64, uint64_t, int64_t)

// Emitted name, then the reference it must match.
#define ONE(X, w) X(swap, w, swap) X(popcount, w, popcount) X(clz, w, clz) X(ctz, w, ctz) \
    X(rotl13_, w, rotl13_) X(rotr13_, w, rotr13_)
#define TWO(X, w)                                                                    \
    X(rotl, w, rotl) X(rotr, w, rotr) X(shl, w, shl) X(shrs, w, shrs)                \
    X(shru, w, shru) X(andnot, w, andnot) X(mins, w, mins) X(minu, w, minu)          \
    X(maxs, w, maxs) X(maxu, w, maxu) X(mask, w, andnot) X(mask_first, w, andnot)    \
    X(pick_lts, w, mins) X(pick_les, w, mins) X(pick_gts, w, maxs)                   \
    X(pick_ges, w, maxs) X(pick_ltu, w, minu) X(pick_leu, w, minu)                   \
    X(pick_gtu, w, maxu) X(pick_geu, w, maxu) X(swap_lts, w, maxs)                   \
    X(swap_les, w, maxs) X(swap_gts, w, mins) X(swap_ges, w, mins)                   \
    X(swap_ltu, w, maxu) X(swap_leu, w, maxu) X(swap_gtu, w, minu) X(swap_geu, w, minu)

#define WORD(w) uint##w##_t
#define DECLARE1(name, w, want) WORD(w) base_##name##w(WORD(w)), tuned_##name##w(WORD(w));
#define DECLARE2(name, w, want) \
    WORD(w) base_##name##w(WORD(w), WORD(w)), tuned_##name##w(WORD(w), WORD(w));
ONE(DECLARE1, 32) ONE(DECLARE1, 64) TWO(DECLARE2, 32) TWO(DECLARE2, 64)
#define INDEX(X) X(1) X(2) X(3)
#define DECLARE3(s) int64_t base_index##s(const void *, int64_t), tuned_index##s(const void *, int64_t);
INDEX(DECLARE3)
uint64_t base_extend(uint32_t), tuned_extend(uint32_t);

static int failures;

static void expect(const char *name, int w, uint64_t x, uint64_t y, uint64_t got, uint64_t want) {
    if (got == want) return;
    if (failures++ >= 20) return;
    put(name);
    put(w == 32 ? "32(" : w == 64 ? "64(" : "(");
    hex(x), put(", "), hex(y), put(") = "), hex(got), put(", expected "), hex(want), put("\n");
}

#define CHECK1(name, w, want)                                                        \
    expect("base_" #name, w, a, 0, base_##name##w(a), want##w(a, 0));                \
    expect("tuned_" #name, w, a, 0, tuned_##name##w(a), want##w(a, 0));
#define CHECK2(name, w, want)                                                        \
    expect("base_" #name, w, a, b, base_##name##w(a, b), want##w(a, b));             \
    expect("tuned_" #name, w, a, b, tuned_##name##w(a, b), want##w(a, b));

static void check(uint64_t x, uint64_t y) {
    {
        uint32_t a = (uint32_t)x, b = (uint32_t)y;
        ONE(CHECK1, 32) TWO(CHECK2, 32)
        expect("base_extend", 64, a, 0, base_extend(a), a);
        expect("tuned_extend", 64, a, 0, tuned_extend(a), a);
    }
    uint64_t a = x, b = y;
    ONE(CHECK1, 64) TWO(CHECK2, 64)
}

#ifdef ATOMICS
int64_t tuned_cas(int64_t *, int64_t, int64_t);
#define OPS(X) X(add, (uint64_t)old + (uint64_t)v) X(swap, v) X(and, old & v) X(or, old | v) X(xor, old ^ v)
#define DECLARE4(name, want) int64_t tuned_##name(int64_t *, int64_t);
OPS(DECLARE4)
enum { THREADS = 4, COUNT = 20000 };
static int64_t total, bits, claimed;

static void *contend(void *arg) {
    int64_t mine = (int64_t)1 << (intptr_t)arg;
    for (int i = 0; i < COUNT; i++) {
        tuned_add(&total, 1);
        // Only this thread changes its bit, so it must see its own writes.
        if (tuned_or(&bits, mine) & mine) abort();
        if (!(tuned_and(&bits, ~mine) & mine)) abort();
        if (tuned_xor(&bits, mine) & mine) abort();
        if (!(tuned_xor(&bits, mine) & mine)) abort();
        int64_t old = claimed, seen;
        while ((seen = tuned_cas(&claimed, old, old + 1)) != old) old = seen;
    }
    return NULL;
}

static void check_atomics(void) {
    static const int64_t words[] = {0, 1, -1, INT64_MAX, INT64_MIN, 0x123456789abcdef};
    for (int i = 0; i < 6; i++) {
        for (int j = 0; j < 6; j++) {
            int64_t old = words[i], v = words[j], cell;
#define CHECK4(name, want)                                                           \
    cell = old;                                                                      \
    expect("returned " #name, 64, old, v, tuned_##name(&cell, v), old);              \
    expect("stored " #name, 64, old, v, cell, (uint64_t)(want));
            OPS(CHECK4)
            cell = old;
            expect("returned cas", 64, old, v, tuned_cas(&cell, v, 42), old);
            expect("stored cas", 64, old, v, cell, old == v ? 42 : old);
        }
    }
    pthread_t threads[THREADS];
    for (intptr_t i = 0; i < THREADS; i++)
        if (pthread_create(&threads[i], NULL, contend, (void *)i)) abort();
    for (int i = 0; i < THREADS; i++) pthread_join(threads[i], NULL);
    expect("contended add", 64, 0, 0, total, THREADS * COUNT);
    expect("contended cas", 64, 0, 0, claimed, THREADS * COUNT);
    expect("contended bits", 64, 0, 0, bits, 0);
}
#endif

static uint64_t next(uint64_t *state) {
    *state += 0x9e3779b97f4a7c15;
    uint64_t z = *state;
    z = (z ^ z >> 30) * 0xbf58476d1ce4e5b9;
    z = (z ^ z >> 27) * 0x94d049bb133111eb;
    return z ^ z >> 31;
}

int main(int argc, char **argv) {
    // The feature bits this CPU must report, or -1 to only print them.
    int64_t found = armature_jit_features();
    int64_t want = argc > 1 ? number(argv[1]) : -1;
    if (want >= 0 && found != want) {
        put("reported features "), hex(found), put(", expected "), hex(want), put("\n");
        return 1;
    }
    int64_t needed = argc > 2 ? number(argv[2]) : 0;
    if (needed & ~found) {
        put("skipped execution, missing features "), hex(needed & ~found), put("\n");
        return 77;
    }
    uint64_t state = 7;
    for (int i = 0; i < 64; i++) {
        uint64_t one = (uint64_t)1 << i;
        check(one, i);
        check(one - 1, one);
        check(~one, -(uint64_t)i);
        check(-one, one - 1);
    }
    check(0, 0);
    check(0x80000000, 0x7fffffff);
    for (int i = 0; i < 20000; i++) {
        uint64_t x = next(&state), y = next(&state);
        check(x, y);
        check(x >> (y & 63), y >> (x & 63));
    }
    int64_t cells[32];
    for (int i = 0; i < 32; i++) cells[i] = (int64_t)next(&state);
    for (int i = -8; i < 8; i++) {
        const char *middle = (const char *)(cells + 16);
        int64_t word;
#define CHECK3(s)                                                                    \
    __builtin_memcpy(&word, middle + ((int64_t)i * (1 << s)), 8);                              \
    expect("base_index", s, i, 0, base_index##s(middle, i), word);                   \
    expect("tuned_index", s, i, 0, tuned_index##s(middle, i), word);
        INDEX(CHECK3)
    }
#ifdef ATOMICS
    check_atomics();
#endif
    if (failures) hex(failures), put(" failures\n");
    return failures != 0;
}
