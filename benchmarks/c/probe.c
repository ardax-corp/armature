#include "workload.h"

SEPARATE U find(const U *table, U key) {
    U slot = (key * 0x9e3779b97f4a7c15) >> 57;
    for (;;) {
        const U *entry = table + slot * 2;
        if (entry[0] == key) return entry[1];
        if (entry[0] == 0) return 0;
        slot = (slot + 1) & 127;
    }
}

U run(void *data, I n) {
    const U *table = data, *keys = table + 256;
    U sum = 0;
    for (I i = 0; i < n; i++) sum = sum * 31 + find(table, keys[i]);
    return sum;
}
