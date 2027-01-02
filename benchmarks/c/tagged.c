#include "workload.h"

SEPARATE U visit(const I *r, U sum) {
    switch (r[0]) {
    case 0: return sum + r[1];
    case 1: return (sum ^ r[1]) * 31;
    case 2: return sum - (U)(r[1] / 10) + (U)(r[1] % 10);
    default: return sum ^ ((U)r[1] + r[0]);
    }
}

U run(void *data, I n) {
    I *record = data;
    U sum = 7;
    for (; n > 0; n--) {
        sum = visit(record, sum);
        record += 2;
    }
    return sum;
}
