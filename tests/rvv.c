// Freestanding scalar caller. Compare packed kernels with the same
// expressions compiled for base RV64, checking the bytes after the 16-byte result.
typedef unsigned long word;
typedef unsigned u32;
typedef struct { word data[8]; } buffer;
#define BINARY(name) \
    extern void *name(void *, const void *, const void *); \
    extern void *name##_scalar(void *, const void *, const void *)
#define UNARY(name) \
    extern void *name(void *, const void *); \
    extern void *name##_scalar(void *, const void *)
#define INTEGER(n) BINARY(mix##n); BINARY(mul##n); BINARY(shl##n); BINARY(shru##n); BINARY(shrs##n); BINARY(shift_sum##n); \
    UNARY(reverse##n); UNARY(pick##n)
#define FLOATING(n) BINARY(fadd##n); BINARY(fsub##n); BINARY(fmul##n); BINARY(fdiv##n); UNARY(freverse##n)
INTEGER(8);
INTEGER(16);
INTEGER(32);
INTEGER(64);
FLOATING(32);
FLOATING(64);
UNARY(broadcast8);

extern word *mul_then_add(word *, const word *, const word *);
extern word *mul_then_add_blocks(word *, const word *, const word *);
extern u32 *array_add(u32 *, const u32 *, const u32 *, word);
extern u32 *sum_nine(u32 *,u32 *,u32 *,u32 *,u32 *,u32 *,u32 *,u32 *,u32 *,u32 *);
extern double dot_pairs(const double *, const double *, word);
extern double product_delta(double *, const double *);
extern double *double_product(double *, const double *, const double *);

static int equal(const buffer *a, const buffer *b) {
    for (int i = 0; i < 8; ++i)
        if (a->data[i] != b->data[i]) return 0;
    return 1;
}

// Exact alias on the left. The other six words must remain untouched.
#define CHECK(name, ...) do { \
    buffer got = a, want = a; \
    if (name(&got, &got, ##__VA_ARGS__) != &got) return __LINE__; \
    name##_scalar(&want, &want, ##__VA_ARGS__); \
    if (!equal(&got, &want)) return __LINE__; \
} while (0)
#define CHECK_INT(n) CHECK(mix##n, &b); CHECK(mul##n, &b); CHECK(shl##n, &b); CHECK(shru##n, &b); CHECK(shrs##n, &b); \
    CHECK(shift_sum##n, &b); CHECK(reverse##n); CHECK(pick##n)
#define CHECK_FP(n) CHECK(fadd##n,&b); CHECK(fsub##n,&b); CHECK(fmul##n,&b); CHECK(fdiv##n,&b); CHECK(freverse##n)

extern unsigned long long run_vector_value(void);

int check_vectors(void) {
    if (run_vector_value()) return __LINE__;
    word state = 0x1341;
    for (int i = 0; i < 256; ++i) {
        buffer a, b;
        for (int j = 0; j < 8; ++j) {
            state = state * 6364136223846793005ul + 1;
            a.data[j] = state;
            state = state * 6364136223846793005ul + 1;
            b.data[j] = i == 0 ? 0 : state;
        }
        CHECK_INT(8);
        CHECK_INT(16);
        CHECK_INT(32);
        CHECK_INT(64);
        CHECK_FP(32);
        CHECK_FP(64);
        CHECK(broadcast8);
    }

    word left[] = {7, 9}, right[] = {5, 6};
    if (mul_then_add(left, left, right) != left || left[0] != 40 || left[1] != 60) return __LINE__;
    if (mul_then_add_blocks(right, left, right) != right || right[0] != 400 || right[1] != 720) return __LINE__;

    u32 a[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10}, out[4];
    if (array_add(a, a, a, 9) != a + 9 || a[9] != 10) return __LINE__;
    for (unsigned i = 0; i < 9; ++i)
        if (a[i] != 2 * (i+1)) return __LINE__;
    if (sum_nine(a,a,a,a,a,a,a,a,a,out) != out) return __LINE__;
    for (int i = 0; i < 4; ++i)
        if (out[i] != 9 * a[i]) return __LINE__;
    double x[6] = {1,2,-3,4,0.5,-1}, y[6] = {-1,2,1.5,2,2,3};
    if (dot_pairs(x,y,3) != 4.5 || dot_pairs(0,0,0) != 0) return __LINE__;
    if (product_delta(x,y) != -2 || x[0] != -1 || x[1] != 4) return __LINE__;
    if (double_product(x,x,y) != x || x[0] != 1 || x[1] != 8) return __LINE__;
    return 0;
}

__asm__(".text\n.globl _start\n_start:\ncall check_vectors\nli a7,93\necall\n");
