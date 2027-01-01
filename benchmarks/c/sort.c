#include "workload.h"

SEPARATE I sift(I *a, I root, I n) {
    I x = a[root];
    for (;;) {
        I child = root * 2 + 1;
        if (child >= n) break;
        if (child + 1 < n && a[child + 1] > a[child]) child++;
        if (x >= a[child]) break;
        a[root] = a[child];
        root = child;
    }
    a[root] = x;
    return root;
}

U run(void *data, I n) {
    I *from = data, *a = from + 256;
    for (I i = 0; i < n; i++) a[i] = from[i];
    for (I k = (U)n >> 1; k > 0;) sift(a, --k, n);
    for (I end = n - 1; end > 0; end--) {
        I top = a[0];
        a[0] = a[end];
        a[end] = top;
        sift(a, 0, end);
    }
    U sum = 0;
    for (I i = 0; i < n; i++) sum = sum * 31 + a[i];
    return sum;
}
