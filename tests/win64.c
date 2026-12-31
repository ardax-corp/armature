// Freestanding Clang/MSVC ABI caller. This object has no CRT dependencies.
#include "platform_vectors.h"
typedef unsigned long long word;
#ifdef CHECK_IMPORTS
#include "platform_imports.h"
#endif
int _fltused;
struct pair { word key; double value; };
extern struct pair make_pair(word, double);
typedef struct pair (*pair_callback)(word, double, word, double);
extern struct pair pair_twice(pair_callback, word, double, word, double);
static struct pair pick_pair(word x, double y, word a, double b) {
    return (struct pair){x - a, y - b};
}
extern word large_frame(word, word);
extern word combine(word, word);
extern word quotient(word, word, word, word);
extern word negative_to_word(double);
typedef double (*callback)(int, double, word, double, float, _Bool);
extern double call_mixed(callback, double, int, double, float, word, _Bool);
#define EACH_PACKET(X) X(1) X(2) X(3) X(4) X(5) X(7) X(8) X(9) X(12) X(16) X(23) X(24)
#define PACKET(N) \
    struct r##N { unsigned char data[N]; }; \
    extern struct r##N relay##N(double, word, struct r##N, float, word); \
    struct r##N change##N(double tag, word key, struct r##N input, float tail, word last) { \
        volatile unsigned char *p = input.data; \
        unsigned delta = tag == 1.5 && tail == -2.75f && last == ~key ? 13 : 0; \
        for (unsigned i = 0; i < N; ++i) p[i] += delta; \
        return input; \
    }
EACH_PACKET(PACKET)

#define CHECK_PACKET(N) do { \
    struct r##N input; \
    for (unsigned i = 0; i < N; ++i) input.data[i] = (unsigned char)(a + i); \
    struct r##N result = relay##N(1.5, b, input, -2.75f, ~b); \
    for (unsigned i = 0; i < N; ++i) \
        if (result.data[i] != (unsigned char)(a + i + 13 + (i ? 0 : a))) return 10 + N; \
} while (0);


static double check(int a, double b, word c, double d, float e, _Bool f) {
    return a == -7 && b == -4.25 && c == 0xfedcba9876543210ULL &&
           d == 1.5 && e == -2.75f && f ? 8.25 : 0;
}

#include "static_data.h"

extern singles4 overwrite_vectors(singles4, double, float, singles4, singles4, singles4,
                                  singles4, singles4);

static int check_private_copies(void) {
    singles4 inputs[6];
    for (int i = 0; i < 6; ++i) inputs[i] = (singles4){i + 1, 2, 3, 4};
    if (typed_many(overwrite_vectors, inputs, 2, 3.5) != 7) return 0;
    for (int i = 1; i < 6; ++i)
        if (inputs[i][0] != i + 1 || inputs[i][3] != 4) return 0;
    return inputs[0][0] == 21 && inputs[0][1] == 12 &&
           inputs[0][2] == 18 && inputs[0][3] == 24;
}

word run_win64(word a, word b) {
    if (!check_private_copies()) return 9;
    if (!check_vectors(a, b)) return 8;
#ifdef CHECK_IMPORTS
    if (!check_imports(a)) return 6;
#endif
    struct pair two = pair_twice(pick_pair, a, 1.25, b, -5.0);
    if (two.key != a - b || two.value != -6.25) return 7;
    if (!check_storage()) return 5;
    if (call_mixed(check, 1.5, -7, -4.25, -2.75f, 0xfedcba9876543210ULL, 1) != 9.75)
        return 0;
    struct pair out = make_pair(b, -3.75);
    if (out.key != b || out.value != -3.75) return 1;
    if (negative_to_word(-0x1.8p63) != 0xc000000000000000ULL) return 2;
    if (quotient(a, b | 1, 17, 31) != ((a / (b | 1) + 17) ^ 31)) return 3;
    if (large_frame(a, b) != 3 * a + (b ^ 13)) return 4;
    EACH_PACKET(CHECK_PACKET)
    return combine(a, b);
}
