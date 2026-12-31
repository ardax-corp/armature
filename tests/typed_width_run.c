// The same scalar boundary works with and without a C __int128 ABI.
typedef unsigned long long Word;
typedef void Operation(Word *);
extern Operation add32, sub32, mul32, div32, rem32, left32, right32, pow32, index32;
extern Operation add128, sub128, mul128, div128, rem128, left128, right128, pow128, index128;

#ifdef CHECK_TRAPS
extern void write_report(const Word *);
#endif
Word report_width(Word reason, Word site) {
#ifdef CHECK_TRAPS
    Word record[] = {1, reason, site};
    write_report(record);
#else
    (void)reason;
    (void)site;
#endif
    return 0;
}

#define SIGN (1ULL << 63)
#define MAX (SIGN - 1)
#define ALL (~0ULL)
#define MIN32 0x80000000ULL
#define MAX32 0x7fffffffULL
struct Case {
    Operation *op;
    Word x, hi, y, upper, low_result, high_result;
};

static const struct Case success[] = {
    {add32, MAX32, 0, 0, 0, MAX32, 0},
    {sub32, MIN32, 0, MIN32, 0, 0, 0},
    {mul32, 0x40000000, 0, -2, 0, MIN32, 0},
    {div32, MIN32, 0, 2, 0, 0xc0000000, 0},
    {rem32, MIN32, 0, -1, 0, 0, 0},
    {left32, 3, 0, 31, 0, MIN32, 0},
    {right32, MIN32, 0, 31, 0, 0xffffffff, 0},
    {pow32, 0xfffffffe, 0, 31, 0, MIN32, 0},
    {index32, MIN32, 0, -1, 0, MIN32, 0},
    {add128, ALL, 0, 1, 0, 0, 1},
    {sub128, 0, 1, 1, 0, ALL, 0},
    {mul128, 0, 1, SIGN, ALL, 0, SIGN},
    {div128, 0, SIGN, 0, 1, SIGN, ALL},
    {rem128, 0, SIGN, ALL, ALL, 0, 0},
    {left128, 3, 0, 127, 0, 0, SIGN},
    {right128, 0, SIGN, 127, 0, ALL, ALL},
    {pow128, -2, ALL, 127, 0, 0, SIGN},
    {pow128, 1, 0, 0, 1, 1, 0},
    {index128, 0, SIGN, ALL, ALL, 0, SIGN},
};
#ifdef CHECK_TRAPS
static const struct Case failures[] = {
    {add32, MAX32, 0, 1, 0, 0, 0},
    {sub32, MIN32, 0, 1, 0, 0, 0},
    {mul32, MIN32, 0, -1, 0, 0, 0},
    {div32, MIN32, 0, -1, 0, 0, 0},
    {div32, 1, 0, 0, 0, 0, 0},
    {rem32, 1, 0, 0, 0, 0, 0},
    {left32, 1, 0, 32, 0, 0, 0},
    {right32, 1, 0, -1, 0, 0, 0},
    {pow32, 1, 0, -1, 0, 0, 0},
    {pow32, 2, 0, 31, 0, 0, 0},
    {pow32, MAX32, 0, 2, 0, 0, 0},
    {index32, -1, 0, 1, 0, 0, 0},
    {add128, ALL, MAX, 1, 0, 0, 0},
    {sub128, 0, SIGN, 1, 0, 0, 0},
    {mul128, 0, SIGN, ALL, ALL, 0, 0},
    {div128, 0, SIGN, ALL, ALL, 0, 0},
    {div128, 1, 0, 0, 0, 0, 0},
    {rem128, 1, 0, 0, 0, 0, 0},
    {left128, 1, 0, 128, 0, 0, 0},
    {right128, 1, 0, 0, 1, 0, 0},
    {pow128, 1, 0, 0, SIGN, 0, 0},
    {pow128, 2, 0, 127, 0, 0, 0},
    {pow128, ALL, MAX, 2, 0, 0, 0},
    {index128, 0, 1, ALL, 0, 0, 0},
};
#endif

int main(int argc, char **argv) {
#ifdef CHECK_TRAPS
    if (argc == 2) {
        unsigned i = (unsigned)(argv[1][0] - 'a');
        if (i >= sizeof failures / sizeof *failures) return 98;
        const struct Case *t = &failures[i];
        Word data[] = {t->x, t->hi, t->y, t->upper};
        t->op(data);
        return 99;
    }
#else
    (void)argc;
    (void)argv;
#endif
    for (unsigned i = 0; i < sizeof success / sizeof *success; ++i) {
        const struct Case *t = &success[i];
        Word data[] = {t->x, t->hi, t->y, t->upper};
        t->op(data);
        if (data[0] != t->low_result || data[1] != t->high_result ||
            data[2] != t->y || data[3] != t->upper) return (int)i + 1;
    }
    return 0;
}
