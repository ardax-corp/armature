// A C callee accepts two independent owner/scalar pairs and returns the owners.
typedef unsigned long long Word;
typedef struct { Word owner, tag; } Left;
typedef struct { Word tag, owner; } Right;
typedef struct { Word first, second; } Both;
extern Both forward_items(Word, Word);

static unsigned calls, errors;
static Word first, second;

Both receive_items(Word a, Word b, Word c, Word d, Word e, Word f, Word g,
                   Left left, Right right) {
    ++calls;
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7) ++errors;
    if (left.tag != a || right.tag != g || left.owner != first || right.owner != second) ++errors;
    return (Both){right.owner, left.owner};
}

int main(void) {
    first = 0x80000000ffffffffULL;
    second = 0x7fffffff00000000ULL;
    for (unsigned i = 0; i < 2; ++i) {
        Both result = forward_items(first, second);
        if (result.first != second || result.second != first) return 1;
        second = first;
    }
    return errors || calls != 2;
}
