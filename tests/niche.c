// The delayed-cast fixture uses a second argument to choose which
// independent tag check guards optional_x's shared field read.
typedef unsigned long word;
extern word optional_x(word *, word *, _Bool);
extern word *optional_value(word *, word *, word *);
extern word result_x(word *, word);
extern word *result_error(word *, word, word *);

static word context[1], sample[7], fallback[7];
static word *retained;

word coil_native_rc(word *ctx, word *object, word action) {
    if (ctx != context || action || retained || !object) __builtin_trap();
    retained = object;
    return 0;
}

int main(void) {
    sample[0] = 2;
    sample[2] = 3 << 8;
    sample[3] = 87;
    word ok = (word)sample, err = ok | 1;
    for (int path = 0; path < 2; ++path) {
        if (optional_x(context, sample, path) != 87) return 1;
        if (optional_x(context, 0, path) != ~0UL) return 2;
    }
    if (result_x(context, ok) != 87 || result_x(context, err) != ~0UL || retained) return 3;
    for (int take = 0; take < 2; ++take) {
        word *expected = take ? sample : fallback;
        if (optional_value(context, take ? sample : 0, fallback) != expected ||
            retained != expected) return 4;
        retained = 0;
        if (result_error(context, take ? err : ok, fallback) != expected ||
            retained != expected) return 5;
        retained = 0;
    }
    return context[0] != 0;
}
