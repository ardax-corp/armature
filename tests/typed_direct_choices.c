// The caller owns these tokens. Both wide tokens end in the same 32 bits.
typedef long long Word;
#define WIDE_ADD 4294967307LL
#define WIDE_SUB (-9223372036854775797LL)
#ifdef WIDE_HANDLES
#define NAMED_ADD WIDE_ADD
#define NAMED_SUB WIDE_SUB
#else
#define NAMED_ADD 11
#define NAMED_SUB 22
#endif

extern Word bump(Word);
extern Word decrease(Word);
extern Word pick_word(_Bool, Word, Word, Word);
extern Word pick_loop(Word, Word, Word);
extern Word named_choice(Word);

static unsigned calls;
static Word tokens[32], arguments[32];

Word invoke_choice(Word handle, Word value) {
    if (calls < 32) {
        tokens[calls] = handle;
        arguments[calls] = value;
    }
    ++calls;
    if (handle == NAMED_ADD || handle == WIDE_ADD) return bump(value);
    if (handle == NAMED_SUB || handle == WIDE_SUB) return decrease(value);
    return 0;
}

static int check_loop(int n, Word a, Word b) {
    calls = 0;
    Word result = pick_loop(n, a, b);
    if (calls != (unsigned)(n > 0 ? n : 0)) return 1;
    // A total alone cannot distinguish reordered callbacks. Check the
    // selected token and the running value at every iteration.
    Word expected = 0;
    for (int i = 0; i < n; ++i) {
        Word handle = i == 0 || i > 3 ? a : b;
        if (tokens[i] != handle || arguments[i] != expected) return 2;
        expected += handle == WIDE_ADD ? 3 : -1;
    }
    return result != expected;
}

int main(void) {
    for (int n = -2; n <= 32; ++n) {
        if (check_loop(n, WIDE_ADD, WIDE_SUB) || check_loop(n, WIDE_SUB, WIDE_ADD)) return 1;
    }
    if (check_loop(7, WIDE_ADD, WIDE_ADD)) return 2;
    for (int i = -1; i <= 1; ++i) {
        Word x = i * 0x1234567887654321LL;
        calls = 0;
        if (pick_word(1, WIDE_ADD, WIDE_SUB, x) != x + 3 ||
            pick_word(0, WIDE_ADD, WIDE_SUB, x) != x - 1) return 3;
        if (calls != 2 || tokens[0] != WIDE_ADD || tokens[1] != WIDE_SUB ||
            arguments[0] != x || arguments[1] != x) return 4;
        calls = 0;
        if (named_choice(x) != (x > 0 ? x + 3 : x - 1)) return 5;
        if (calls != 1 || tokens[0] != (x > 0 ? NAMED_ADD : NAMED_SUB) ||
            arguments[0] != x) return 6;
    }
    return 0;
}
