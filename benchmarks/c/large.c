#include "workload.h"

#define STEP(k) \
    if ((k) % 8 == 7 ? (k) < 1000 : x < y) { \
        U a = x + ((k) + 1); \
        x = a ^ y; \
        y = a; \
    } else { \
        U m = y * ((k) + 3); \
        y = x; \
        x = m; \
    }
#define FOUR(k) STEP(k) STEP(k + 1) STEP(k + 2) STEP(k + 3)
#define TWENTY(k) FOUR(k) FOUR(k + 4) FOUR(k + 8) FOUR(k + 12) FOUR(k + 16)

U run(void *data, I n) {
    U *q = data, x = q[0], y = q[1];
    for (; n > 0; n--) {
        TWENTY(0) TWENTY(20) TWENTY(40) TWENTY(60)
        TWENTY(80) TWENTY(100) TWENTY(120) TWENTY(140)
    }
    return x ^ y;
}
