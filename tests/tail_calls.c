// Runs the functions of testing/tail_calls.coil. A chain of ten million
// calls needs at least 160 MB of stack unless each link gives up its frame.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef long long word;
enum { LONG = 10000000 };

typedef struct { word x, y; } words_t;
typedef struct { double x, y; } doubles_t;
typedef struct { word x; double y; } mixed_t;
typedef struct { float x, y; } floats_t;
typedef struct { word at[4]; } block_t;

word even(word), odd(word);
#define TEN(t) t, t, t, t, t, t, t, t, t, t
typedef word rotate(word, TEN(word), word, word);
rotate turn_left, turn_right, shrink;
word grow(word, word);
words_t words_a(word, word, word), words_b(word, word, word);
doubles_t doubles_a(word, double, double);
mixed_t mixed_a(word, word, double);
floats_t floats_a(word, float, float);
#define THREE double, float, word
double blend_a(word, THREE, THREE, THREE, THREE, THREE, THREE, THREE, THREE, THREE, THREE);
typedef word busy(word, word, word, word, word, double, double);
busy busy_a16, busy_a3000, busy_a20000, busy_a70000;
typedef word turn3(word, void *, word);
turn3 through3;
typedef word turn13(word, void *, TEN(word), word);
turn13 through13;
word hand_out(unsigned char *, word);
word hand_over(word (*)(word, word), word, word);
void mark_a(word, word *);
block_t build_a(word, word);

static void check(int good, const char *name, word n) {
    if (!good) {
        printf("%s failed at %lld\n", name, n);
        exit(1);
    }
}

floats_t make_floats(float x, float y) { return (floats_t){x, y}; }

// Destroy every register that a call may change, and read the frame.
__attribute__((noinline)) word clobber(unsigned char *place, word size) {
    memset(place, 0xa5, size - 8);
#if defined(__x86_64__)
    __asm__ volatile("mov $-1, %%r11\n\tmov %%r11, %%r10\n\tmov %%r11, %%r9\n\tmov %%r11, %%r8\n\t"
                     "pcmpeqd %%xmm5, %%xmm5\n\tmovdqa %%xmm5, %%xmm4\n\tmovdqa %%xmm5, %%xmm3"
                     ::: "r8", "r9", "r10", "r11", "xmm3", "xmm4", "xmm5");
#elif defined(__aarch64__)
    __asm__ volatile("mov x9, #-1\n\tmov x16, x9\n\tmov x17, x9\n\tfmov d16, x9\n\tfmov d30, x9"
                     ::: "x9", "x16", "x17", "v16", "v30");
#elif defined(__riscv)
    __asm__ volatile("li t0, -1\n\tmv t1, t0\n\tmv t6, t0\n\tfmv.d.x ft0, t0\n\tfmv.d.x fa7, t0"
                     ::: "t0", "t1", "t6", "ft0", "fa7");
#endif
    word last;
    memcpy(&last, place + size - 8, 8);
    return last & 7;
}

__attribute__((noinline)) static word subtract(word x, word y) { return x - y; }

static word digest(const word *v, int count) {
    word sum = 0;
    for (int i = 1; i < count; i++) sum += v[i] * (2 * i + 1);
    return sum;
}

static void rotations(word n) {
    word v[13], t[13];
    for (int i = 0; i < 13; i++) v[i] = i * 1000003LL + 7;
#define PASS v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12]
    word got = turn_left(n, PASS);
    for (word k = 0; k < n; k++) {
        int by = k % 2 ? 5 : 1;
        for (int i = 0; i < 12; i++) t[i + 1] = v[(i + by) % 12 + 1];
        memcpy(v, t, sizeof v);
    }
    check(got == digest(v, 13), "rotation", n);
    v[2] = 0;
    for (int i = 2; i < 13; i++) v[i] = 31 * i;
    got = through3(n, (void *)through3, v[2]);
    check(got == (word)through3 * 3 + v[2] * 5, "pointer", n);
    v[1] = (word)through13;
    got = through13(n, (void *)through13, v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12]);
    for (word k = 0; k < n; k++) {
        word first = v[2];
        memmove(v + 2, v + 3, 10 * sizeof *v);
        v[12] = first;
    }
    check(got == digest(v, 13), "pointer with stack arguments", n);
}

static void results(word n) {
    word turn = n % 2;
    words_t w = words_a(n, 11, 22);
    check(w.x == (turn ? 22 : 11) && w.y == (turn ? 11 : 22), "two words", n);
    doubles_t d = doubles_a(n, 1.5, -2.5);
    check(d.x == (turn ? -2.5 : 1.5) && d.y == (turn ? 1.5 : -2.5), "two doubles", n);
    mixed_t m = mixed_a(n, 5, 0.25);
    check(m.x == 5 + 3 * n && m.y == 0.25, "a word and a double", n);
    floats_t f = floats_a(n, 1.25f, 8);
    check(f.x == (turn ? 8 : 1.25f) && f.y == (turn ? 1.25f : 8), "two floats", n);
    word total = 1;
    mark_a(n, &total);
    check(total == 1 + 2 * n, "no result", n);
    block_t b = build_a(n, 9);
    for (int i = 0; i < 4; i++) check(b.at[i] == 9 + 3 * n + i, "buffer", n);
}

static void blends(word n) {
    double v[31], want = 0;
    for (int i = 1; i < 31; i++) v[i] = i * 8 + (i % 3 == 0 ? 0 : 0.5);
    double got = blend_a(n, v[1], v[2], v[3], v[4], v[5], v[6], v[7], v[8], v[9], v[10], v[11], v[12],
        v[13], v[14], v[15], v[16], v[17], v[18], v[19], v[20], v[21], v[22], v[23], v[24], v[25],
        v[26], v[27], v[28], v[29], v[30]);
    for (int i = 0; i < 30; i++) want += v[(i + 3 * (n % 10)) % 30 + 1] * (2 * i + 3);
    check(got == want, "floats", n);
}

static void calls(const char *name, busy f, word n) {
    word v[5] = {n, 1, 2, 3, 4};
    double x = 100.75, y = 2.5;
    word got = f(n, v[1], v[2], v[3], v[4], x, y);
    for (word k = n; k > 0; k--) {
        word a = v[1], b = v[2], c = v[3], d = v[4];
        if (k % 4) {
            v[1] = b, v[2] = a, v[3] = d, v[4] = c;
        } else {
            v[1] = a + 2 * (a & 7), v[2] = c, v[3] = d, v[4] = b;
        }
        double z = x;
        x = y, y = z;
    }
    check(got == digest(v, 5) + (word)(x - y), name, n);
}

#ifdef __linux__
typedef __int128 wide;
typedef float lanes __attribute__((vector_size(16)));
wide giant_a(word, wide, word, wide, wide, wide, wide);
#ifndef __riscv
lanes lanes_a(word, lanes, lanes, double, lanes);
#endif
static void wides(word n) {
    wide v[7], t[7];
    for (int i = 0; i < 7; i++) v[i] = ((wide)(i * 77 + 1) << 70) + i;
    v[2] = -5;
    wide got = giant_a(n, v[1], (word)v[2], v[3], v[4], v[5], v[6]), want = v[2];
    for (word k = 0; k < n; k++) {
        memcpy(t, v, sizeof v);
        v[1] = t[3], v[3] = t[4], v[4] = t[5], v[5] = t[6], v[6] = t[1];
    }
    for (int i = 1; i < 7; i++) if (i != 2) want += v[i] * (2 * i + 1);
    check(got == want, "I128", n);
#ifndef __riscv
    lanes l[3] = {{1, 2, 3, 4}, {5, 6, 7, 8}, {9, 10, 11, 12}};
    lanes r = lanes_a(n, l[0], l[1], 0.5, l[2]);
    check(!memcmp(&r, &l[n % 3], 16), "vector", n);
#endif
}
#endif

static void all(word n) {
    check(even(n) == (n % 2 == 0), "even", n);
    rotations(n);
    results(n);
    blends(n);
    calls("saved registers", busy_a16, n);
    calls("a page", busy_a3000, n % 100000);
    calls("five pages", busy_a20000, n % 100000);
    calls("a large frame", busy_a70000, n % 100000);
    unsigned char place[16] = {[8] = 13};
    check(hand_over(subtract, 4, 9) == 5, "a C function", n);
    check(hand_out(place, 16) == 5 && place[0] == 0xa5, "a named C function", n);
#ifdef __linux__
    wides(n);
#endif
}

int main(void) {
    for (word n = 0; n < 50; n++) all(n);
    // One ordinary call for each link that needs more stack arguments.
    for (word n = 0; n < 7; n++) {
        word v[13];
        for (int i = 0; i < 13; i++) v[i] = i + 2;
        word got = shrink(n, PASS);
        for (word k = 0; k < n; k++) {
            word sum = digest(v, 13);
            for (int i = 1; i < 13; i++) v[i] = sum + i;
        }
        check(got == digest(v, 13), "more stack arguments", n);
    }
    all(LONG);
    all(LONG + 1);
    puts("tail calls passed");
}
