#include "workload.h"

SEPARATE U walk(U *data, I n) {
    return n < 2 ? 1 : walk(data, n - 1) + walk(data, n - 2) + data[n];
}

U run(void *data, I n) {
    return walk(data, n);
}
