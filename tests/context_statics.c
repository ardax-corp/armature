// Format 35 NativeCtx prefix through statics_len.
typedef __UINT64_TYPE__ word;
typedef __INT64_TYPE__ integer;
struct context { word prefix[9]; word *slots; word length; };
extern integer bump(struct context *, integer);
extern integer reset_to(struct context *, integer);
extern double set_scale(struct context *, double);
extern _Bool toggle(struct context *);

static struct context *failed;
static word calls, reason, site;
word report_slot(struct context *ctx, word code, word index) {
    failed = ctx;
    reason = code;
    site = index;
    ++calls;
    return 99;
}

int main(void) {
    word first[] = {7, 0x8000000000000000ULL, 0xff02};
    word second[] = {11, 0, 0x101};
    static struct context a, b;
    a.slots = first;
    b.slots = second;
    a.length = b.length = 3;
    if (bump(&a, -2) != 5 || reset_to(&b, 17) != 17 || first[0] != 5 || second[0] != 17) return 1;
    union { word bits; double value; } nan = {.bits = 0x7ff8000000000012ULL}, old;
    old.value = set_scale(&a, nan.value);
    if (old.bits != 0x8000000000000000ULL || first[1] != nan.bits || second[1]) return 2;
    if (!toggle(&a) || toggle(&b) || first[2] != 1 || second[2] || calls) return 3;

    b.length = 2;
    if (toggle(&b) || calls != 1 || failed != &b || reason || site != 7 || second[2]) return 4;
    a.length = 1;
    if (set_scale(&a, 2.0) != 0 || calls != 2 || failed != &a || reason || site != 5 ||
        first[1] != nan.bits) return 5;
    b.length = 0;
    b.slots = 0;
    if (reset_to(&b, 42) || calls != 3 || failed != &b || reason || site != 4) return 6;
    if (bump(&b, 1) || calls != 4 || failed != &b || reason || site != 0) return 7;
    first[0] = __INT64_MAX__;
    if (bump(&a, 1) || calls != 5 || failed != &a || reason != 1 || site != 3 ||
        first[0] != __INT64_MAX__) return 8;
    return 0;
}
