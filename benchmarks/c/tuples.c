#include "workload.h"

typedef struct { U a, b; } Words;
typedef struct { double a, b; } Doubles;

SEPARATE Words step(U a, U b) { return (Words){a * 3 + b, a ^ (b >> 7)}; }
SEPARATE Doubles blend(double a, double b) { return (Doubles){a * 0.5 + b, b * 0.5 - a}; }

U run(void *data, I n) {
    U *q = data, a = q[0], b = q[1];
    double x = (double)(I)q[2], y = (double)(I)q[3];
    for (; n > 0; n--) {
        Words r = step(a, b);
        Doubles s = blend(x, y);
        a = r.a;
        b = r.b;
        x = s.a;
        y = s.b;
    }
    U i, j;
    memcpy(&i, &x, 8);
    memcpy(&j, &y, 8);
    return (a ^ b) + i + j;
}
