// The native context is the first visible argument even when the ABI
// supplies an implicit result pointer. AArch64 returns Three and Four in FP registers.
typedef long long I;
typedef unsigned long Word;
typedef struct { I left; double scale; I right; } Mixed;
typedef struct { I key; double value; I positive; } Reading;
typedef struct { double a, b, c; } Three;
typedef struct { double a, b, c, d; } Four;
typedef struct { I active, key; double value; I empty, last; } Packet;

extern Mixed triple$words(Word *, I, double, I);
extern Three three_doubles$words(Word *, double, double, double);
extern Four four_doubles$words(Word *, double, double);
extern Packet packet$words(Word *, I, double, _Bool);
extern I word_mix(Word *, I, I);
extern double shifted(Word *, double, double, double);
extern double diagonal(Word *, double, double);
extern double amount_if(Word *, I, double, _Bool);
extern Reading reading$words(Word *, const Word *);
extern I read_if(Word *, const Word *);
extern double total(Word *, const Word *);
extern double combined(Word *, const Word *);
extern Three scores$words(Word *, const Word *);
extern Four expanded$words(Word *, const Word *);

static Word context, reports;

#ifndef TRAPPING
static Word first_site, last_site;
static Word report(Word *ctx, Word reason, Word site) {
    if (ctx != &context || reason != 0) __builtin_trap();
    if (!context) {
        first_site = site;
        context = 2;
    }
    last_site = site;
    ++reports;
    return 0;
}

#ifdef SPLIT
// Site numbers are object-local. Check the order of handlers instead.
static Word trace;
Word provider_bail(Word *ctx, Word reason, Word site) {
    trace = trace * 10 + 1;
    return report(ctx, reason, site);
}

Word middle_bail(Word *ctx, Word reason, Word site) {
    trace = trace * 10 + 2;
    return report(ctx, reason, site);
}

Word product_bail(Word *ctx, Word reason, Word site) {
    trace = trace * 10 + 3;
    return report(ctx, reason, site);
}

static int propagated(Word expected) {
    Word actual = trace;
    trace = 0;
    return actual == expected;
}
#else
Word product_bail(Word *ctx, Word reason, Word site) {
    return report(ctx, reason, site);
}

static int propagated(Word expected) {
    (void)expected;
    return first_site != last_site;
}
#endif
#endif

int main(int argc, char **argv) {
#ifdef TRAPPING
    if (argc == 2) {
        // Back both slots with storage but mark only the key as present.
        Word short_sample[] = {2, 0, 1 << 8, 7, 0};
        if (argv[1][0] == 'r') (void)read_if(&context, short_sample);
        else (void)total(&context, short_sample);
        return 23;
    }
#else
    (void)argc;
    (void)argv;
#endif
    const I big = 0x123456789abcdefLL;
    Mixed m = triple$words(&context, big, -0.0, -13);
    union { double d; Word bits; } zero = {m.scale};
    if (m.left != -13 || zero.bits != (1UL << 63) || m.right != big) return 1;
    // Both calls share a local result buffer. The first value must survive the second.
    if (word_mix(&context, big, -71) != (big ^ -71LL)) return 2;
    Three a = three_doubles$words(&context, -1.5, 2.25, 4.0);
    if (a.a != 4.0 || a.b != -1.5 || a.c != 2.25) return 3;
    if (shifted(&context, -1.5, 2.25, 4.0) != 7.75) return 4;
    Four b = four_doubles$words(&context, 6.5, 2.0);
    if (b.a != 6.5 || b.b != 2.0 || b.c != 8.5 || b.d != 4.5) return 5;
    if (diagonal(&context, 6.5, 2.0) != 38.25) return 6;
    Packet p = packet$words(&context, big, -3.25, 1);
    if (p.active != 1 || p.key != big || p.value != -3.25 || p.empty || p.last != 37) return 7;
    p = packet$words(&context, big, -3.25, 0);
    if (p.active || p.key || p.value != 3.25 || p.empty != 1 || p.last != big) return 8;
    if (amount_if(&context, big, -3.25, 1) != -3.25 ||
        amount_if(&context, big, -3.25, 0) != 4.25) return 9;

    // Inline slots of a native Measure with key 7 and value 2.5.
    Word sample[] = {2, 0, 2 << 8, 7, 0x4004000000000000UL};
    Reading reading = reading$words(&context, sample);
    if (reading.key != 7 || reading.value != 2.5 || reading.positive != 1) return 10;
    Three values = scores$words(&context, sample);
    if (values.a != 2.5 || values.b != 3.5 || values.c != 4.5) return 11;
    Four expanded = expanded$words(&context, sample);
    if (expanded.a != 2.5 || expanded.b != 3.5 || expanded.c != 4.5 || expanded.d != 10.5)
        return 12;
    if (read_if(&context, sample) != 7 || total(&context, sample) != 11.5) return 13;
#ifdef SPLIT
    if (combined(&context, sample) != 10.5) return 21;
#endif
    sample[3] = 0;
    if (read_if(&context, sample) != 37 || context || reports) return 14;
#ifdef SPLIT
    if (combined(&context, sample) != 0.0 || context || reports) return 22;
#endif

#ifndef TRAPPING
    // reading and scores both fail while reading the absent second slot.
    // The scalar caller must propagate the panic before consuming any fields.
    sample[2] = 1 << 8;
    if (read_if(&context, sample) || context != 2 || reports != 2 || !propagated(13))
        return 15;
    context = 0;
    // The second panic also crosses a wide-to-wide call in expanded.
    if (total(&context, sample) != 0.0 || context != 2 || reports != 5 || !propagated(123))
        return 16;
    // A pending panic must stop even an otherwise successful call sequence.
    if (word_mix(&context, big, -71) || reports != 6 || context != 2) return 17;
    if (diagonal(&context, 6.5, 2.0) != 0.0 || reports != 7 || context != 2) return 18;
#ifdef __aarch64__
    // Only the HFA contract defines the result registers on failure.
    context = 0;
    Three failed = scores$words(&context, sample);
    if (context != 2 || reports != 8 || failed.a || failed.b || failed.c) return 19;
    context = 0;
    Four outer = expanded$words(&context, sample);
    if (context != 2 || reports != 10 || outer.a || outer.b || outer.c || outer.d) return 20;
#endif
#endif
    return 0;
}
