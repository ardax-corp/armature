#include "workload.h"

#define EACH(F) \
    F(0, 1) F(1, 2) F(2, 3) F(3, 4) F(4, 5) F(5, 6) F(6, 7) F(7, 8) \
    F(8, 9) F(9, 10) F(10, 11) F(11, 12) F(12, 13) F(13, 14) F(14, 15) F(15, 16) \
    F(16, 17) F(17, 18) F(18, 19) F(19, 20) F(20, 21) F(21, 22) F(22, 23) F(23, 0)
#define LOAD(j, k) U v##j = q[j];
#define NEXT(j, k) U n##j = v##j + (v##k ^ c);
#define MOVE(j, k) v##j = n##j;
#define MIX(j, k) if (j) sum = (sum * 31) ^ v##j;

U run(void *data, I n) {
    U *q = data;
    EACH(LOAD)
    for (U c = n; (I)c > 0; c--) {
        EACH(NEXT)
        EACH(MOVE)
    }
    U sum = v0;
    EACH(MIX)
    return sum;
}
