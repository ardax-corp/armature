#include "workload.h"

#define EACH(F) F(0) F(1) F(2) F(3) F(4) F(5) F(6) F(7) F(8) F(9) F(10) F(11)
#define LOAD(j) U v##j = q[j] + j;
#define CALL(j) sum = mix(sum, v##j, n);

SEPARATE U mix(U sum, U value, U count) { return (sum * 31 + value) ^ count; }

U run(void *data, I n) {
    U *q = data;
    EACH(LOAD)
    U sum = 1;
    for (; n > 0; n--) {
        EACH(CALL)
    }
    return sum;
}
