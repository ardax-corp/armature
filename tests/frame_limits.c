// Call every function in the generated frame table with live values, stack
// arguments and a stack walk, then check what survived in its frame.
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef int64_t word;
typedef word (*callback)(word *, word, word, word, word, word, word, word, word, word, word, word, word, word,
                         double, double, double, double, double, double, double, double, double, double, double, double,
                         float, float, float, float, float, float, float, float, float, float, float, float);
typedef word (*entry)(callback, word *, word, word, word, word, word, word, word, word, word, double, float, word);

#define CASE(name, size, live, gap) word name(callback, word *, word, word, word, word, word, word, word, word, word, double, float, word);
#define CALL(name, count) word name(word (*)(word, ...), word *);
#include FRAME_CASES
#undef CASE
#undef CALL

static entry current;
static int run(const char *name, entry f, word size, int live, int gap, word last);

#if defined(__linux__)
#define WALK_CALLER run
static int generated_frame(uintptr_t pc) { return pc == (uintptr_t)current; }
#include "walk_owner.h"
#endif
word frame_mark(word value);

// Called on both sides of a far branch, after the frame has been used.
static int marks;
word frame_mark(word value) {
#if defined(__linux__)
    check_stack();
#endif
    marks++;
    return value;
}

static word data[16384];
static int count;

__attribute__((noinline)) static word inspect(word *buffer, word size,
        word a, word b, word c, word d, word e, word f, word g, word h, word i, word j, word k, word l,
        double da, double db, double dc, double dd, double de, double df, double dg, double dh, double di, double dj, double dk, double dl,
        float fa, float fb, float fc, float fd, float fe, float ff, float fg, float fh, float fi, float fj, float fk, float fl) {
    word words[] = {a, b, c, d, e, f, g, h, i, j, k, l};
    double doubles[] = {da, db, dc, dd, de, df, dg, dh, di, dj, dk, dl};
    float singles[] = {fa, fb, fc, fd, fe, ff, fg, fh, fi, fj, fk, fl};
    for (int n = 0; n < 12; n++) {
        int from = count - 1 - n;
        if (words[n] != 1000003LL * from + 1 || doubles[n] != from * 3 + 0.5 || singles[n] != from * 5 + 0.25f) abort();
    }
    if (buffer[0] != 11 || (buffer[size / 8 - 1] != 99 && buffer[size / 8 - 1] != 104)) abort();
    buffer[size / 8 - 1] += 5;
#if defined(__linux__)
    check_stack();
#endif
    memset(data, 0, sizeof data);
    return 1000;
}

__attribute__((noinline, noclone)) static int run(const char *name, entry f, word size, int live, int gap, word last) {
    current = f;
    count = live < 12 ? 12 : live;
    word sum = 2000 + 11 + (99 + 10) + 18;
    for (int n = 0; n < count; n++) {
        double x = n * 3 + 0.5;
        float y = n * 5 + 0.25f;
        data[n] = 1000003LL * n + 1;
        memcpy(&data[count + n], &x, 8);
        memcpy((char *)&data[2 * count] + 4 * n, &y, 4);
        sum += data[n];
    }
    // Floating additions must run in the emitted order to match.
    double want = 0.5;
    float single = 0.25f;
    for (int n = 1; n < count; n++) {
        want += n * 3 + 0.5;
        single += n * 5 + 0.25f;
    }
    want += 7.75;
    single += 2.5f;
    // Only the distant block adds the last word and reads the buffer again.
    if (gap && last >= 18)
        for (int n = 0; n < gap; n++) sum = (word)((uint64_t)(sum ^ last) + (uint64_t)last);
    else
        sum += last + (gap ? 99 + 10 : 0);
    marks = 0;
    word actual = f(inspect, data, 11, 12, 13, 14, 15, 16, 17, 18, last, 7.75, 2.5f, 99);
    double x;
    float y;
    memcpy(&x, data, 8);
    memcpy(&y, data + 1, 4);
    if (actual != sum || x != want || y != single || marks != !!gap) {
        fprintf(stderr, "%s (%lld): %lld %lld %f %f %f %f\n", name, (long long)size, (long long)actual,
                (long long)sum, x, want, y, single);
        return 1;
    }
    return 0;
}

static word add_words(word n, ...) {
    va_list args;
    va_start(args, n);
    word sum = n;
    for (int i = 1; i < n; i++) {
        word value = va_arg(args, word);
        if (value != data[i]) abort();
        sum += value * i;
    }
    va_end(args);
    return sum;
}

static int call(const char *name, word (*f)(word (*)(word, ...), word *), int n) {
    word want = n;
    for (int i = 0; i < 268; i++) {
        data[i] = 7919LL * i + 5;
        want += i >= 256 ? data[i] : i < n ? data[i] * i : 0;
    }
    word actual = f(add_words, data);
    if (actual != want) fprintf(stderr, "%s: %lld %lld\n", name, (long long)actual, (long long)want);
    return actual != want;
}

int main(void) {
    int cases = 0;
#define CALL(name, count) if (call(#name, name, count)) return 1; cases++;
#define CASE(name, size, live, gap) \
    if (run(#name, name, size, live, gap, 3) || run(#name, name, size, live, gap, 40)) return 1; \
    cases += 2;
#include FRAME_CASES
    printf("%d frames passed\n", cases);
    return 0;
}
