#ifndef CROSS_ENTRY
#include <stdio.h>
#endif

// Stand-in runtime. Only this shim knows the representation of a handle.
struct text {
    long refs;
    const char *value;
};

extern long choose_text(_Bool first, long a, long b);
extern long sign_text(long n, long negative, long zero, long positive);
static long calls;

long retain_text(long handle) {
    ++calls;
    ++((struct text *)handle)->refs;
    return handle;
}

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
        long x = choose_text(n < 0, (long)&a, (long)&b);
        if (consume(x, n < 0 ? &a : &b, before)) return 1;
        long y = sign_text(n, (long)&a, (long)&b, (long)&c);
        if (consume(y, n < 0 ? &a : n == 0 ? &b : &c, before + 1)) return 2;
        if (a.refs != 1 || b.refs != 1 || c.refs != 1) return 3;
    }
    // Aliased arguments still transfer exactly one reference.
    long before = calls;
    if (choose_text(0, (long)&a, (long)&a) != (long)&a) return 4;
    if (calls != before + 1 || a.refs != 2) return 5;
    --a.refs;
    return 0;
}

#ifdef RETAINED_MAIN
int main(void) {
    return check_retained();
}
#endif
