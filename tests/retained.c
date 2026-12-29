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
#endif
    return 0;
}

#ifdef RETAINED_MAIN
int main(void) {
    return check_retained();
}
#endif
