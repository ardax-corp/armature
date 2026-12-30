typedef __UINT64_TYPE__ word;

struct tag {
    _Bool active;
    short delta;
    unsigned value;
};
struct trio { unsigned char bytes[3]; };

extern struct tag apply_tag(word, word, word, word, word, word, word, word, struct tag);
extern struct trio reverse_trio(struct trio);

struct tag external_tag(word a, word b, word c, word d, word e, word f, word g, word h,
                        struct tag t) {
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7 || h != 8)
        return (struct tag){0, 0, 0};
    t.value ^= t.active ? 0xabcdef01u : 0x12345678u;
    t.delta = t.delta < 0 ? 13 : -19;
    return t;
}

struct doubles { double x, y; };
#define D6 double a, double b, double c, double d, double e, double f,
#define D7 D6 double g,
#define D8 D7 double h,
#define FIRST6 (a == 1 && b == 2 && c == 3 && d == 4 && e == 5 && f == 6)
#define REST word i, word j, word k, word l, word m, word n, word o, \
             struct doubles p, struct doubles q, float tail
#define DOUBLES(N, PREFIX, OK) \
    extern word exchange_doubles_##N(PREFIX REST); \
    word check_doubles_##N(PREFIX REST) { \
        union { double d; word bits; } zero = {q.y}; \
        return (OK) && i == 11 && j == 12 && k == 13 && l == 14 && m == 15 && \
               n == 16 && o == 17 && p.x == 3.25 && p.y == -9.5 && q.x == 1.25 && \
               zero.bits == ((word)1 << 63) && tail == -2.75f; \
    }
DOUBLES(0, , 1)
DOUBLES(6, D6, FIRST6)
DOUBLES(7, D7, FIRST6 && g == 7)
DOUBLES(8, D8, FIRST6 && g == 7 && h == 8)
#undef REST

static int test_doubles(void) {
    struct doubles p = {-0.0, -9.5}, q = {1.25, 3.25};
#define VALUES 11,12,13,14,15,16,17,p,q,-2.75f
    return exchange_doubles_0(VALUES) && exchange_doubles_6(1,2,3,4,5,6,VALUES) &&
           exchange_doubles_7(1,2,3,4,5,6,7,VALUES) && exchange_doubles_8(1,2,3,4,5,6,7,8,VALUES);
#undef VALUES
}

struct doubles3 { double v[3]; };
struct doubles4 { double v[4]; };

extern struct doubles4 rotate_hfa(double, double, double, double);
extern struct doubles3 callback_hfa(double (*)(double), double);
extern struct doubles3 read_hfa(double (*)(double), double);

static double add_two(double x) { return x + 2.0; }

static int check_hfa_moves(void) {
    struct doubles4 rotation = rotate_hfa(1.0, -2.0, 3.5, -4.5);
    if (rotation.v[0] != -2.0 || rotation.v[1] != 3.5 ||
        rotation.v[2] != -4.5 || rotation.v[3] != 1.0) return 0;
    struct doubles3 direct = callback_hfa(add_two, 4.25);
    struct doubles3 buffered = read_hfa(add_two, 4.25);
    return direct.v[0] == 4.25 && direct.v[1] == 6.25 && direct.v[2] == -4.25 &&
           buffered.v[0] == 4.25 && buffered.v[1] == 6.25 && buffered.v[2] == -4.25;
}

#define DOUBLE_RESULTS(N) \
    struct doubles##N make_hfa##N(double input, word tag) { \
        struct doubles##N out = {{0}}; \
        out.v[N-1] = tag == 99 ? input : 0.0; \
        return out; \
    } \
    static struct doubles##N callback##N(double input, word tag) { \
        struct doubles##N out = {{input, -0.0, 42.5}}; \
        out.v[N-1] = tag == 99 ? 5.25 : 0.0; \
        return out; \
    } \
    extern struct doubles##N repeat_hfa##N(double); \
    extern struct doubles##N combine_hfa##N(struct doubles##N *, \
        struct doubles##N (*)(double, word), double, word); \
    static int check_hfa_result##N(void) { \
        union { double d; word bits; } nan = {.bits = 0x7ff8000000001234ULL}, field; \
        struct doubles##N repeated = repeat_hfa##N(nan.d); \
        for (unsigned i = 0; i < N; ++i) { \
            field.d = repeated.v[i]; \
            if (field.bits != nan.bits) return 0; \
        } \
        struct { word before; struct doubles##N scratch; word after; } box = {13, {{0}}, 17}; \
        struct doubles##N answer = combine_hfa##N(&box.scratch, callback##N, -7.5, 99); \
        if (box.before != 13 || box.after != 17 || box.scratch.v[0] != -7.5 || \
            box.scratch.v[N-1] != 5.25) return 0; \
        field.d = answer.v[1]; \
        return answer.v[0] == -7.5 && field.bits == ((word)1 << 63) && \
               answer.v[2] == -7.5 && answer.v[N-1] == (N == 3 ? -7.5 : 5.25); \
    }
DOUBLE_RESULTS(3)
DOUBLE_RESULTS(4)

#define D4 double a, double b, double c, double d,
#define D5 D4 double e,
#define FIRST4 (a == 1 && b == 2 && c == 3 && d == 4)
#define HFA(N, P, PREFIX, OK) \
    extern word doubles_##N##_##P(PREFIX struct doubles##N, double, word); \
    word check_doubles_##N##_##P(PREFIX struct doubles##N p, double tail, word tag) { \
        union { double d; word u; } zero = {p.v[1]}; \
        return (OK) && p.v[0] == 3.25 && p.v[N-1] == -1.5 && \
               zero.u == ((word)1 << 63) && (N == 3 || p.v[2] == 42.5) && \
               tail == -7.25 && tag == 99; \
    }
#define HFA_CASES(N) \
    HFA(N, 0, , 1) \
    HFA(N, 4, D4, FIRST4) \
    HFA(N, 5, D5, FIRST4 && e == 5) \
    HFA(N, 6, D6, FIRST6) \
    HFA(N, 7, D7, FIRST6 && g == 7) \
    HFA(N, 8, D8, FIRST6 && g == 7 && h == 8)
HFA_CASES(3)
HFA_CASES(4)

static int test_hfa(void) {
    struct doubles3 three = {{-1.5, -0.0, 3.25}};
    struct doubles4 four = {{-1.5, -0.0, 42.5, 3.25}};
    const word expected = ((word)1 << 63) | 1;
#define CHECK_HFA(N, X) \
    (doubles_##N##_0(X,-7.25,99) == expected && \
     doubles_##N##_4(1,2,3,4,X,-7.25,99) == expected && \
     doubles_##N##_5(1,2,3,4,5,X,-7.25,99) == expected && \
     doubles_##N##_6(1,2,3,4,5,6,X,-7.25,99) == expected && \
     doubles_##N##_7(1,2,3,4,5,6,7,X,-7.25,99) == expected && \
     doubles_##N##_8(1,2,3,4,5,6,7,8,X,-7.25,99) == expected)
    return CHECK_HFA(3, three) && CHECK_HFA(4, four) &&
           three.v[0] == -1.5 && four.v[0] == -1.5;
}

struct integer_double { word key; double value; };
struct double_integer { double value; word key; };

#define G5 word i, word j, word k, word l, word m,
#define G7 G5 word n, word o,
#define G8 G7 word last,
#define CHECK5 (i == 11 && j == 12 && k == 13 && l == 14 && m == 15)
#define CHECK7 (CHECK5 && n == 16 && o == 17)
struct floats3 { float v[3]; };
struct floats4 { float v[4]; };

#define FLOAT_RESULT(N) \
    static struct floats##N produce##N(float x) { \
        union { unsigned u; float f; } nan = {0x7fc01234u}; \
        struct floats##N out = {{x, nan.f, 42.5f}}; \
        out.v[N-1] = -0.0f; \
        return out; \
    } \
    extern struct floats##N reverse_floats##N(struct floats##N *, struct floats##N (*)(float), float); \
    static int test_result##N(void) { \
        struct { unsigned before; struct floats##N tmp; unsigned after; } box = {9, {{0}}, 17}; \
        struct floats##N out = reverse_floats##N(&box.tmp, produce##N, -1.5f); \
        union { float f; unsigned u; } zero = {out.v[0]}, nan = {out.v[1]}; \
        return box.before == 9 && box.after == 17 && zero.u == 0x80000000u && \
               nan.u == 0x7fc01234u && (N == 3 || out.v[2] == 42.5f) && out.v[N-1] == -1.5f; \
    }
FLOAT_RESULT(3)
FLOAT_RESULT(4)

#define FLOATS(N, P, PREFIX, OK) \
    extern word floats_##N##_##P(PREFIX struct floats##N, float, word); \
    word check_floats_##N##_##P(PREFIX struct floats##N p, float tail, word tag) { \
        union { float f; unsigned u; } zero = {p.v[0]}, nan = {p.v[1]}; \
        return (OK) && zero.u == 0x80000000u && nan.u == 0x7fc01234u && \
               p.v[N-1] == -1.5f && (N == 3 || p.v[2] == 42.5f) && \
               tail == -7.25f && tag == 99; \
    }
#define FLOAT_CASES(N) \
    FLOATS(N, 0, , 1) \
    FLOATS(N, 4, D4 G7, FIRST4 && CHECK7) \
    FLOATS(N, 5, D5 G7, FIRST4 && e == 5 && CHECK7) \
    FLOATS(N, 6, D6 G7, FIRST6 && CHECK7) \
    FLOATS(N, 7, D7 G7, FIRST6 && g == 7 && CHECK7) \
    FLOATS(N, 8, D8 G7, FIRST6 && g == 7 && h == 8 && CHECK7)
FLOAT_CASES(3)
FLOAT_CASES(4)

static int test_floats(void) {
    union { float f; unsigned u; } nan = {.u = 0x7fc01234u};
    struct floats3 three = {{-1.5f, nan.f, -0.0f}};
    struct floats4 four = {{-1.5f, nan.f, 42.5f, -0.0f}};
#define LAST(X) 11,12,13,14,15,16,17,X,-7.25f,99
#define CHECK_FLOATS(N, X) \
    (floats_##N##_0(X,-7.25f,99) && \
     floats_##N##_4(1,2,3,4,LAST(X)) && \
     floats_##N##_5(1,2,3,4,5,LAST(X)) && \
     floats_##N##_6(1,2,3,4,5,6,LAST(X)) && \
     floats_##N##_7(1,2,3,4,5,6,7,LAST(X)) && \
     floats_##N##_8(1,2,3,4,5,6,7,8,LAST(X)))
    return CHECK_FLOATS(3, three) && CHECK_FLOATS(4, four);
#undef LAST
}

#define REST struct integer_double p, struct double_integer q, word tag, double tail
#define MIX64(NAME, PREFIX, OK) \
    extern word exchange_mixed64_##NAME(PREFIX REST); \
    word check_mixed64_##NAME(PREFIX REST) { \
        union { double d; word bits; } zero = {q.value}; \
        return (OK) && p.key == 0xfedcba9876543210ULL && p.value == 1.25 && \
               zero.bits == ((word)1 << 63) && q.key == 0x8000000000000042ULL && \
               tag == 41 && tail == -3.5; \
    }
MIX64(0_0, , 1)
MIX64(5_7, G5 D7, CHECK5 && FIRST6 && g == 7)
MIX64(7_0, G7, CHECK7)
MIX64(0_8, D8, FIRST6 && g == 7 && h == 8)
MIX64(7_8, G7 D8, CHECK7 && FIRST6 && g == 7 && h == 8)
MIX64(8_0, G8, CHECK7 && last == 18)
#undef REST

static int test_mixed64(void) {
    struct integer_double p = {0x8000000000000042ULL, -0.0};
    struct double_integer q = {1.25, 0xfedcba9876543210ULL};
#define VALUES p,q,41,-3.5
    return exchange_mixed64_0_0(VALUES) &&
           exchange_mixed64_5_7(11,12,13,14,15,1,2,3,4,5,6,7,VALUES) &&
           exchange_mixed64_7_0(11,12,13,14,15,16,17,VALUES) &&
           exchange_mixed64_0_8(1,2,3,4,5,6,7,8,VALUES) &&
           exchange_mixed64_7_8(11,12,13,14,15,16,17,1,2,3,4,5,6,7,8,VALUES) &&
           exchange_mixed64_8_0(11,12,13,14,15,16,17,18,VALUES);
#undef VALUES
}

struct integer_double make_id(word key, double value) {
    return (struct integer_double){~key, value};
}

struct double_integer make_di(double value, word key) {
    return (struct double_integer){value, ~key};
}

static struct integer_double keep_id(word key, double value) {
    return (struct integer_double){key, value};
}

static struct double_integer keep_di(double value, word key) {
    return (struct double_integer){value, key};
}

extern struct double_integer reorder_item(word, double);
extern struct integer_double reverse_id(word *, struct integer_double (*)(word, double));
extern struct double_integer reverse_di(word *, struct double_integer (*)(double, word));

static int test_mixed_results(unsigned float_first) {
    const word key = 0x8000000000000042ULL;
    const word nan = 0x7ff8000000001234ULL;
    const word zero = (word)1 << 63;
    const unsigned k = float_first, v = 1 - k;
    word bits[68];
    for (unsigned i = 0; i < 32; ++i) {
        bits[2*i + k] = key + i;
        bits[2*i + v] = i ? nan + i : zero;
    }
    union { double d; word u; } weight;
    if (float_first) {
        struct double_integer answer = reverse_di(bits, keep_di);
        if (answer.key != key) return 0;
        weight.d = answer.value;
    } else {
        struct integer_double answer = reverse_id(bits, keep_id);
        if (answer.key != key) return 0;
        weight.d = answer.value;
    }
    if (weight.u != zero) return 0;
    if (bits[k] != key + 31 || bits[2 + k] != ~(key + 31)) return 0;
    if (bits[v] != nan + 31 || bits[2 + v] != nan + 31) return 0;
    for (unsigned i = 0; i < 32; ++i) {
        unsigned pos = 66 - 2*i;
        if (bits[pos + k] != key + i || bits[pos + v] != (i ? nan + i : zero)) return 0;
    }
    return 1;
}

struct doubles make_doubles(double x, double y) {
    return (struct doubles){y, x};
}

static struct doubles keep_doubles(double x, double y) {
    return (struct doubles){x, y};
}

extern struct doubles flip_doubles(double, double);
extern struct doubles reverse_doubles(word *, struct doubles (*)(double, double));

static int test_double_results(void) {
    struct doubles flip = flip_doubles(1.25, -2.75);
    if (flip.x != -2.75 || flip.y != 1.25) return 0;
    const word base = 0x7ff8000000001000ULL;
    word bits[68];
    for (unsigned i = 0; i < 64; ++i) bits[i] = base + i;
    bits[0] = (word)1 << 63;
    struct doubles answer = reverse_doubles(bits, keep_doubles);
    union { double d; word u; } x = {answer.x}, y = {answer.y};
    if (x.u != ((word)1 << 63) || y.u != base + 1) return 0;
    if (bits[0] != base + 62 || bits[1] != base + 63) return 0;
    if (bits[2] != base + 63 || bits[3] != base + 62) return 0;
    for (unsigned i = 0; i < 32; ++i) {
        if (bits[4 + 2*i] != (i == 31 ? (word)1 << 63 : base + 62 - 2*i)) return 0;
        if (bits[5 + 2*i] != base + 63 - 2*i) return 0;
    }
    return 1;
}

struct pair { float x, y; };
struct pair external_pair(float x, float y) {
    return (struct pair){y, x};
}

static struct pair identity_pair(float x, float y) {
    return (struct pair){x, y};
}

extern struct pair reverse_words(word *);
extern struct pair combine_pairs(float, float, struct pair (*)(float, float));
extern word reverse_pair_0(struct pair, float);
extern word reverse_pair_6(double, double, double, double, double, double, struct pair, float);
extern word reverse_pair_7(double, double, double, double, double, double, double, struct pair, float);
extern word reverse_pair_8(double, double, double, double, double, double, double, double, struct pair, float);

extern word reverse_pair_full(double, double, double, double, double, double, double, double,
                              word, word, word, word, word, word, word, word, struct pair, float);
struct wrapper { float value; };
extern struct wrapper negate_wrapper(struct wrapper);

static word payload(struct pair p, float tail) {
    union { float f; unsigned bits; } x = {p.x}, y = {p.y};
    return tail == 6.25f ? (word)x.bits << 32 | y.bits : 0;
}

word check_pair_0(struct pair p, float tail) {
    return payload(p, tail);
}

word check_pair_6(double a, double b, double c, double d, double e, double f,
                  struct pair p, float tail) {
    return a == 1 && b == 2 && c == 3 && d == 4 && e == 5 && f == 6 ? payload(p, tail) : 0;
}

word check_pair_7(double a, double b, double c, double d, double e, double f,
                  double g, struct pair p, float tail) {
    return g == 7 ? check_pair_6(a,b,c,d,e,f,p,tail) : 0;
}

word check_pair_8(double a, double b, double c, double d, double e, double f,
                  double g, double h, struct pair p, float tail) {
    return h == 8 ? check_pair_7(a,b,c,d,e,f,g,p,tail) : 0;
}

word check_pair_full(double a, double b, double c, double d, double e, double f, double g, double h,
                     word i, word j, word k, word l, word m, word n, word o, word q,
                     struct pair p, float tail) {
    if (i != 1 || j != 2 || k != 3 || l != 4 || m != 5 || n != 6 || o != 7 || q != 8)
        return 0;
    return check_pair_8(a,b,c,d,e,f,g,h,p,tail);
}

struct float_first { float value; unsigned tag; };
struct integer_first { unsigned tag; float value; };

struct integer_first make_integer_first(unsigned tag, float value) {
    return (struct integer_first){tag ^ 0xabcdef01u, value};
}

static struct float_first make_float_first(unsigned tag, float value) {
    union { float f; unsigned bits; } x = {value};
    x.bits ^= 0x80000000u;
    return (struct float_first){x.f, tag};
}

typedef struct float_first (*factory)(unsigned, float);
extern struct integer_first integer_result(unsigned, float, factory);
extern struct float_first float_result(unsigned, float, factory);

static word mixed_payload(struct integer_first p, float tail, word end) {
    union { float f; unsigned bits; } x = {p.value};
    return tail == 6.25f && end == 42 ? (word)p.tag << 32 | x.bits : 0;
}

extern word mixed_fp0(struct float_first, float, word);
word check_mixed_fp0(struct integer_first p, float t, word end) {
    return mixed_payload(p, t, end);
}

extern word mixed_fp7(double, double, double, double, double, double, double, struct float_first, float, word);
word check_mixed_fp7(double a, double b, double c, double d, double e, double f, double g, struct integer_first p, float t, word end) {
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7) return 0;
    return mixed_payload(p, t, end);
}

extern word mixed_fp8(double, double, double, double, double, double, double, double, struct float_first, float, word);
word check_mixed_fp8(double a, double b, double c, double d, double e, double f, double g, double h, struct integer_first p, float t, word end) {
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7 || h != 8) return 0;
    return mixed_payload(p, t, end);
}

extern word mixed_gp0(struct float_first, float, word);
word check_mixed_gp0(struct integer_first p, float t, word end) {
    return mixed_payload(p, t, end);
}

extern word mixed_gp7(word, word, word, word, word, word, word, struct float_first, float, word);
word check_mixed_gp7(word a, word b, word c, word d, word e, word f, word g, struct integer_first p, float t, word end) {
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7) return 0;
    return mixed_payload(p, t, end);
}

extern word mixed_gp8(word, word, word, word, word, word, word, word, struct float_first, float, word);
word check_mixed_gp8(word a, word b, word c, word d, word e, word f, word g, word h, struct integer_first p, float t, word end) {
    if (a != 1 || b != 2 || c != 3 || d != 4 || e != 5 || f != 6 || g != 7 || h != 8) return 0;
    return mixed_payload(p, t, end);
}

struct nine { unsigned char bytes[9]; };
extern unsigned ninth_byte(struct nine);
extern struct nine swap_ends(word, word);

struct nine make_nine(word low, word high) {
    struct nine result;
    for (unsigned i = 0; i < 8; ++i) result.bytes[i] = low >> (8 * i);
    result.bytes[8] = high;
    return result;
}
struct words { word x, y; };

struct words make_words(word x, word y) {
    return (struct words){y, x};
}

static struct words invert_words(word x, word y) {
    return (struct words){~x, ~y};
}

extern struct words reverse_results(word *, struct words (*)(word, word));

static word check_words(struct words a, double factor, struct words b, unsigned tail) {
    return a.x == 0xfedcba9876543210ULL && a.y == 3 && factor == 1.25 &&
           b.x == 2 && b.y == 0x8000000000000001ULL && tail == 0xdeadbeefu;
}

extern word exchange_words_0(struct words, double, struct words, unsigned);
word check_words_0(struct words a, double factor, struct words b, unsigned tail) {
    return check_words(a, factor, b, tail);
}

extern word exchange_words_5(word, word, word, word, word, struct words, double, struct words, unsigned);
word check_words_5(word p0, word p1, word p2, word p3, word p4,
                   struct words a, double factor, struct words b, unsigned tail) {
    if (p0 != 1 || p1 != 2 || p2 != 3 || p3 != 4 || p4 != 5) return 0;
    return check_words(a, factor, b, tail);
}

extern word exchange_words_7(word, word, word, word, word, word, word, struct words, double, struct words, unsigned);
word check_words_7(word p0, word p1, word p2, word p3, word p4, word p5, word p6,
                   struct words a, double factor, struct words b, unsigned tail) {
    if (p0 != 1 || p1 != 2 || p2 != 3 || p3 != 4 || p4 != 5 || p5 != 6 || p6 != 7) return 0;
    return check_words(a, factor, b, tail);
}

extern word exchange_words_8(word, word, word, word, word, word, word, word, struct words, double, struct words, unsigned);
word check_words_8(word p0, word p1, word p2, word p3, word p4, word p5, word p6, word p7,
                   struct words a, double factor, struct words b, unsigned tail) {
    if (p0 != 1 || p1 != 2 || p2 != 3 || p3 != 4 || p4 != 5 || p5 != 6 || p6 != 7 || p7 != 8) return 0;
    return check_words(a, factor, b, tail);
}

struct triple { word x, y; double weight; };
typedef struct triple (*triple_factory)(word, word, double);
extern struct triple build_triple(word, word, word, word, word, word, word, word, word, double);
extern struct triple call_triple(struct triple *, triple_factory, word, word, double);

struct triple external_triple(word x, word y, double weight) {
    return (struct triple){x + 1, y - 2, weight + 0.5};
}

static struct triple triple_callback(word x, word y, double weight) {
    return (struct triple){x ^ 42, y ^ 17, -weight};
}

// Each record ends with one element beyond the second eight-byte slot.
// Force a real write to the callee's parameter, even in optimized builds.
#define PACKET(N, TYPE, COUNT) \
struct packet##N { TYPE elements[COUNT]; }; \
extern word auto_packet##N(struct packet##N, struct words, word, void *, void *, word, word, word); \
extern word packet##N(struct packet##N, struct words, word, void *, void *, word, word, word); \
word check_packet##N(struct packet##N p, struct words pair, word a, void *s, void *t, \
                     word b, word c, word d) { \
    volatile unsigned char *bytes = (volatile unsigned char *)&p; \
    if (pair.x != 17 || pair.y != 18 || a != 19 || b != 20 || c != 21 || d != 22 || s == t) \
        return 0; \
    if (bytes[0] != 77) return 0; \
    for (unsigned i = 1; i < sizeof p; ++i) if (bytes[i] != i + 128) return 0; \
    bytes[0] = 99; \
    return 100; \
} \
static int run_packet##N(void) { \
    struct packet##N p; \
    unsigned char *bytes = (unsigned char *)&p; \
    for (unsigned i = 0; i < sizeof p; ++i) bytes[i] = i + 128; \
    struct { struct packet##N data; unsigned char guard; } s, t; \
    s.guard = 13; t.guard = 14; \
    word value = packet##N(p, (struct words){17,18}, 19, &s.data, &t.data, 20, 21, 22); \
    word local = auto_packet##N(p, (struct words){17,18}, 19, &s.data, &t.data, 20, 21, 22); \
    if (local != value) return 0; \
    word tail = 0; \
    for (unsigned i = 16; i < sizeof p; ++i) tail |= (word)bytes[i] << (8*(i-16)); \
    return value == (177 ^ tail) && bytes[0] == 128 && s.guard == 13 && t.guard == 14; \
}

PACKET(1, unsigned char, 17)
PACKET(2, unsigned short, 9)
PACKET(4, unsigned, 5)
PACKET(8, word, 3)

typedef unsigned __int128 wide;
#define WORDS1 word a
#define WORDS5 WORDS1, word b, word c, word d, word e
#define WORDS7 WORDS5, word f, word g
#define WORDS9 WORDS7, word h, word i
#define VALUES1 1
#define VALUES5 VALUES1, 2, 3, 4, 5
#define VALUES7 VALUES5, 6, 7
#define VALUES9 VALUES7, 8, 9
#define SUM1 a
#define SUM5 SUM1 + b + c + d + e
#define SUM7 SUM5 + f + g
#define SUM9 SUM7 + h + i
#define WIDE_ARGUMENT(N) \
wide consume_wide_##N(WORDS##N, wide x, word tail) { \
    return x + ((wide)(SUM##N) << 64) + tail; \
} \
extern wide wide_argument_##N(WORDS##N, wide, word, wide (*)(WORDS##N, wide, word)); \
static int check_argument_##N(void) { \
    wide x = ((wide)0xabcde7654321ULL << 64) | (word)-2; \
    wide first = consume_wide_##N(VALUES##N, x + ((wide)5 << 64) + 3, 23); \
    return wide_argument_##N(VALUES##N, x, 23, consume_wide_##N) == \
           consume_wide_##N(VALUES##N, first, 23); \
}
WIDE_ARGUMENT(1)
WIDE_ARGUMENT(5)
WIDE_ARGUMENT(7)
WIDE_ARGUMENT(9)

extern word wide_loop(word, wide, word (*)(wide));
static word combine_wide(wide x) {
    return (word)x + 7 * (word)(x >> 64);
}

#define MIXED_WIDE WORDS5, double f0, double f1, double f2, double f3, double f4, \
    double f5, double f6, double f7, double f8, wide value, word tail
extern wide wide_mixed(MIXED_WIDE);
wide consume_mixed_wide(MIXED_WIDE) {
    if (SUM5 != 15 || f0 + f1 + f2 + f3 + f4 + f5 + f6 + f7 + f8 != 45.0 || tail != 92)
        return 0;
    return value;
}

static int check_mixed_wide(void) {
    wide x = ((wide)1234567 << 64) | (word)-3;
    if (wide_loop(5, x, combine_wide) != combine_wide(x + ((wide)25 << 64) + 15)) return 0;
    return wide_mixed(VALUES5, 1, 2, 3, 4, 5, 6, 7, 8, 9, x, 92) == x + ((wide)11 << 64) + 7;
}

extern wide wide_pressure(const wide *);
static int check_wide_pressure(word seed) {
    wide values[12], total = -1;
    for (unsigned i = 0; i < 12; ++i) {
        values[i] = ((wide)(seed + i * 7) << 64) | (word)(i - seed);
        total += values[i];
    }
    return wide_pressure(values) == total;
}

extern wide wide_result(word, word, wide (*)(word, word));
wide external_wide(word a, word b) {
    return ((wide)(a + 9) << 64) | (b ^ 42);
}

static int check_wide(word lo, word hi) {
    wide x = ((wide)hi << 64) | lo;
    wide constant = ((wide)(word)-2 << 64) | (word)-1;
    wide expect = (x ^ external_wide(lo, hi)) + external_wide(hi, lo) + constant;
    return wide_result(lo, hi, external_wide) == expect;
}

extern word aligned_locals(word);
_Static_assert(_Alignof(__int128) == 16, "wide integer alignment");
word check_alignment(void *first, word *small, void *second, word *other) {
    if (((word)first | (word)second) & 15) return 0;
    if (((word)small | (word)other) & 7) return 0;
    volatile __int128 *a = first, *b = second;
    *a = ((__int128)5 << 64) | 3;
    *b = ((__int128)7 << 64) | 4;
    *other = 8;
    return *a == (((__int128)5 << 64) | 3) && *b == (((__int128)7 << 64) | 4)
        && *small == 42 && *other == 8;
}

extern word local_triple(word, word, double);
extern word local_loop(word);
int run_float_records(void) {
    if (!test_result3() || !test_result4()) return __LINE__;
    if (!test_floats()) return __LINE__;
    if (!check_hfa_moves()) return __LINE__;
    if (!check_hfa_result3() || !check_hfa_result4()) return __LINE__;
    if (!test_hfa()) return __LINE__;
    struct double_integer reordered = reorder_item(42, -1.75);
    if (reordered.key != ~(word)42 || reordered.value != -1.75) return __LINE__;
    if (!test_mixed_results(0) || !test_mixed_results(1)) return __LINE__;
    if (!test_mixed64()) return __LINE__;
    if (!test_double_results()) return __LINE__;
    if (!test_doubles()) return __LINE__;
    return 0;
}

int run_integer_records(void) {
    if (!check_mixed_wide()) return __LINE__;
    if (!check_argument_1()) return __LINE__;
    if (!check_argument_5()) return __LINE__;
    if (!check_argument_7()) return __LINE__;
    if (!check_argument_9()) return __LINE__;
    if (!check_wide_pressure(23)) return __LINE__;
    if (!check_wide(-1, 1) || !check_wide(0x8123abcd9876ULL, -7)) return __LINE__;
    if (aligned_locals(42) != 43) return __LINE__;
    if (local_triple(17, 81, -2.25) != 82) return __LINE__;
    if (local_loop(1) != 0 || local_loop(37) != 36) return __LINE__;
    if (!run_packet1() || !run_packet2() || !run_packet4() || !run_packet8()) return __LINE__;
    struct triple built = build_triple(1,2,3,4,5,6,7,8,0xface0123456789abULL,3.75);
    if (built.x != 36 || built.y != 0xface0123456789abULL || built.weight != 3.75)
        return __LINE__;
    struct { word before; struct triple temp; word after; } box = {123, {0, 0, 0}, 456};
    struct triple called = call_triple(&box.temp, triple_callback, 10, 4, 2.25);
    if (box.before != 123 || box.after != 456) return __LINE__;
    if (box.temp.x != 32 || box.temp.y != 21 || box.temp.weight != -2.25) return __LINE__;
    if (called.x != 22 || called.y != 30 || called.weight != 2.75) return __LINE__;
    word results[68];
    const word base = 0xfff8000000000000ULL;
    for (unsigned i = 0; i < 64; ++i) results[i] = base + i;
    struct words answer_words = reverse_results(results, invert_words);
    if (answer_words.x != base || answer_words.y != base + 1) return __LINE__;
    if (results[0] != ~(base + 62) || results[1] != ~(base + 63)) return __LINE__;
    if (results[2] != base + 63 || results[3] != base + 62) return __LINE__;
    for (unsigned i = 0; i < 32; ++i) {
        if (results[4 + 2*i] != base + 62 - 2*i) return __LINE__;
        if (results[5 + 2*i] != base + 63 - 2*i) return __LINE__;
    }
    struct nine nine = {{1,2,3,4,5,6,7,8,0xfe}};
    if (ninth_byte(nine) != 0xfe) return __LINE__;
    struct nine swapped = swap_ends(0x0807060504030201ULL, 0xff00fe);
    if (swapped.bytes[0] != 0xfe || swapped.bytes[8] != 1) return __LINE__;
    for (unsigned i = 1; i < 8; ++i)
        if (swapped.bytes[i] != i + 1) return __LINE__;
    struct words first = {0x8000000000000001ULL, 2};
    struct words second = {3, 0xfedcba9876543210ULL};
    if (!exchange_words_0(first,1.25,second,0xdeadbeefu)) return __LINE__;
    if (!exchange_words_5(1,2,3,4,5,first,1.25,second,0xdeadbeefu)) return __LINE__;
    if (!exchange_words_7(1,2,3,4,5,6,7,first,1.25,second,0xdeadbeefu)) return __LINE__;
    if (!exchange_words_8(1,2,3,4,5,6,7,8,first,1.25,second,0xdeadbeefu)) return __LINE__;
    word words[32];
    for (unsigned i = 0; i < 32; ++i) words[i] = 0x7ff8abc080000000ULL + i;
    struct pair last = reverse_words(words);
    if (payload(last, 6.25f) != 0x8000001f7ff8abc0ULL) return __LINE__;
    for (unsigned i = 0; i < 32; ++i)
        if (words[i] != 0x7ff8abc080000000ULL + (31 - i)) return __LINE__;
    if (negate_wrapper((struct wrapper){2.5f}).value != -2.5f) return __LINE__;
    // A packed pair can also look like a NaN when interpreted as a double.
    const unsigned samples[][2] = {
        {0x80000000u, 0x7fc12345u}, {0x7ff81234u, 0x7ff80001u},
        {0x3fc00000u, 0xc1200000u}, {1, 0x80000001u}
    };
    for (unsigned k = 0; k < 4; ++k) {
        union { unsigned bits; float f; } x = {samples[k][0]}, y = {samples[k][1]};
        struct pair p = {x.f, y.f};
        word expected = (word)y.bits << 32 | x.bits;
        struct integer_first ir = integer_result(y.bits, x.f, make_float_first);
        if (mixed_payload(ir, 6.25f, 42) != expected) return __LINE__;
        struct float_first fr = float_result(y.bits, x.f, make_float_first);
        union { float f; unsigned bits; } field = {fr.value};
        if (fr.tag != (y.bits ^ 0xabcdef01u) || field.bits != (x.bits ^ 0x80000000u))
            return __LINE__;
        struct float_first mixed = {x.f, y.bits};
        if (mixed_fp0(mixed,6.25f,42) != expected) return __LINE__;
        if (mixed_fp7(1,2,3,4,5,6,7,mixed,6.25f,42) != expected) return __LINE__;
        if (mixed_fp8(1,2,3,4,5,6,7,8,mixed,6.25f,42) != expected) return __LINE__;
        if (mixed_gp0(mixed,6.25f,42) != expected) return __LINE__;
        if (mixed_gp7(1,2,3,4,5,6,7,mixed,6.25f,42) != expected) return __LINE__;
        if (mixed_gp8(1,2,3,4,5,6,7,8,mixed,6.25f,42) != expected) return __LINE__;
        struct pair combined = combine_pairs(x.f, y.f, identity_pair);
        if (payload(combined, 6.25f) != expected) return __LINE__;
        if (reverse_pair_0(p, 6.25f) != expected) return __LINE__;
        if (reverse_pair_6(1,2,3,4,5,6,p,6.25f) != expected) return __LINE__;
        if (reverse_pair_7(1,2,3,4,5,6,7,p,6.25f) != expected) return __LINE__;
        if (reverse_pair_8(1,2,3,4,5,6,7,8,p,6.25f) != expected) return __LINE__;
        if (reverse_pair_full(1,2,3,4,5,6,7,8,1,2,3,4,5,6,7,8,p,6.25f) != expected)
            return __LINE__;
    }
    for (unsigned i = 0; i < 8; ++i) {
        struct tag input = {i & 1, (i & 2) ? -32768 : 32767, (i & 4) ? 0xfffffff0u : 1};
        struct tag output = apply_tag(1, 2, 3, 4, 5, 6, 7, 8, input);
        int step = input.delta < 0 ? 13 : -19;
        unsigned expected = (input.value + input.delta) ^ (input.active ? 0x12345678u : 0xabcdef01u);
        if (output.active == input.active || output.delta != step) return __LINE__;
        if (output.value != expected + step) return __LINE__;
    }
    struct trio bytes = {{0xff, 0x80, 0x01}};
    struct trio answer = reverse_trio(bytes);
    if (answer.bytes[0] != 1 || answer.bytes[1] != 128 || answer.bytes[2] != 255)
        return __LINE__;
    return 0;
}

int run_records(void) {
    int line = run_float_records();
    return line ? line : run_integer_records();
}

#ifdef NATIVE_TEST
int main(void) { return run_records(); }
#endif
