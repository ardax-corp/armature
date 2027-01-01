#include "workload.h"

U run(void *data, I n) {
    U *q = data, total = 0, mixed = 8, sums = 24;
    I most = 16;
    for (I i = 0; i < n; i++) {
        U x = q[i];
        total += x;
        mixed ^= x * 3;
        if ((I)x > most) most = x;
        sums += most;
    }
    U r = total;
    r = r * 31 ^ mixed;
    r = r * 31 ^ (U)most;
    r = r * 31 ^ sums;
    return r;
}
