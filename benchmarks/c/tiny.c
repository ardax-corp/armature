#include "workload.h"

#define GROUPS(F) \
    F(0, 1, 2, 3) F(4, 5, 6, 7) F(8, 9, 10, 11) F(12, 13, 14, 15) \
    F(16, 17, 18, 19) F(20, 21, 22, 23) F(24, 25, 26, 27) F(28, 29, 30, 31) \
    F(32, 33, 34, 35) F(36, 37, 38, 39) F(40, 41, 42, 43) F(44, 45, 46, 47)
#define DEFINE(a, b, c, d) \
    SEPARATE U tiny##a(U x) { return x + (a * 5 + 3); } \
    SEPARATE U tiny##b(U x) { return x ^ (b * 5 + 3); } \
    SEPARATE U tiny##c(U x) { return x * (c * 5 + 3); } \
    SEPARATE U tiny##d(U x) { return (x >> 1) + (d * 5 + 3); }
#define APPLY(a, b, c, d) \
    x = tiny##a(x); \
    x = tiny##b(x); \
    x = tiny##c(x); \
    x = tiny##d(x);

GROUPS(DEFINE)

U run(void *data, I n) {
    U x = *(U *)data;
    for (; n > 0; n--) {
        GROUPS(APPLY)
    }
    return x;
}
