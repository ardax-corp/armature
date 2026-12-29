#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

// Stand-in runtime. Only this shim knows the representation of a handle.
struct text {
    long refs;
    const char *value;
};

static long calls;

long retain_text(long handle) {
    ++calls;
    ++((struct text *)handle)->refs;
    return handle;
}

#ifdef COIL_RC
extern long choose_text(long ctx, _Bool first, long a, long b);
extern long sign_text(long ctx, long n, long negative, long zero, long positive);
extern long choose_owned(long ctx, _Bool first, long a, long b) __asm__("choose_text$own");
#define CONTEXT (long)&calls,
static long releases;

extern long numbers(long, long, long);
extern long doubles(long, double, double);
extern long flags(long, _Bool, _Bool);
extern long octets(long, long, long);

extern long size(long, long);
extern long size_owned(long, long) __asm__("size$own");
extern _Bool fits(long, long, long);

static struct text sample;
static long length, storage;
static unsigned long values[3];

long coil_native_len(long handle) {
    return handle == (long)&sample && sample.refs == 1 ? length : -1;
}

long coil_native_alloc(long ctx, long kind, long words, long n, long tag) {
    if (ctx != (long)&calls || kind || !words || n < 1 || n > 3 || sample.refs)
        return (long)&sample;
    length = n;
    storage = tag;
    for (long i = 0; i < n; ++i) values[i] = ((unsigned long *)words)[i];
    return (long)&sample;
}

static int matches(long result, long n, long tag, unsigned long a, unsigned long b) {
    int ok = result == (long)&sample && sample.refs == 1 && length == n && storage == tag
             && values[0] == a && values[1] == b && (n == 2 || values[2] == a);
    sample.refs = length = 0;
    return ok;
}

long coil_native_rc(long ctx, long word, long how) {
    if (ctx != (long)&calls) return 0;
    if (how == 0) retain_text(word);
    if (how == 1) {
        ++releases;
        --((struct text *)word)->refs;
    }
    return 0;
}
#else
extern long choose_text(_Bool first, long a, long b);
extern long sign_text(long n, long negative, long zero, long positive);
#define CONTEXT
#endif

static int consume(long result, struct text *expected, long before) {
    if (calls != before + 1 || result != (long)expected || expected->refs != 2) return 1;
#ifndef CROSS_ENTRY
    puts(expected->value);
#endif
    --expected->refs;
    return 0;
}

int check_retained(void) {
    struct text a = {1, "red"}, b = {1, "blue"}, c = {1, "green"};
    for (long n = -2; n <= 2; ++n) {
        long before = calls;
        long x = choose_text(CONTEXT n < 0, (long)&a, (long)&b);
        if (consume(x, n < 0 ? &a : &b, before)) return 1;
        long y = sign_text(CONTEXT n, (long)&a, (long)&b, (long)&c);
        if (consume(y, n < 0 ? &a : n == 0 ? &b : &c, before + 1)) return 2;
        if (a.refs != 1 || b.refs != 1 || c.refs != 1) return 3;
    }
    // Aliased arguments still transfer exactly one reference.
    long before = calls;
    if (choose_text(CONTEXT 0, (long)&a, (long)&a) != (long)&a) return 4;
    if (calls != before + 1 || a.refs != 2) return 5;
    --a.refs;
#ifdef COIL_RC
    // Each position supplies a separate reference, even for aliases.
    before = calls;
    for (int first = 0; first < 2; ++first) {
        a.refs = b.refs = 2;
        long out = choose_owned(CONTEXT first, (long)&a, (long)&b);
        if (out != (long)(first ? &a : &b)) return 6;
        if (a.refs != 1 + first || b.refs != 2 - first) return 7;
        --((struct text *)out)->refs;
    }
    a.refs = 3;
    if (choose_owned(CONTEXT 1, (long)&a, (long)&a) != (long)&a) return 8;
    if (a.refs != 2 || releases != 3 || calls != before) return 9;
    --a.refs;
    long xs = numbers(CONTEXT -4, 5);
    if (size(CONTEXT xs) != 3 || !matches(xs, 3, 1, -4, 5)) return 10;
    if (!matches(doubles(CONTEXT 1.5, -0.0), 2, 1, 0x8000000000000000UL,
                 0x3ff8000000000000UL)) return 11;
    if (!matches(flags(CONTEXT 0, 1), 2, 3, 0, 1)) return 12;
    long bytes = octets(CONTEXT 1, 255);
    if (!fits(CONTEXT bytes, 2) || fits(CONTEXT bytes, 3)) return 13;
    if (!matches(bytes, 2, 3, 255, 1)) return 14;
    xs = numbers(CONTEXT 1, 2);
    if (size_owned(CONTEXT xs) != 3 || sample.refs || releases != 4) return 15;
#endif
    return 0;
}

#ifdef RETAINED_MAIN
int main(void) {
    return check_retained();
}
#endif
