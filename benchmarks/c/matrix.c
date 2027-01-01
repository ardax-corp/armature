#include "workload.h"

U run(void *data, I n) {
    double *left = data, *right = left + 144, *out = left + 288;
    for (I i = 0; i < n; i++) {
        for (I j = 0; j < n; j++) {
            double sum = 0;
            for (I k = 0; k < n; k++) sum += left[i * n + k] * right[k * n + j];
            out[i * n + j] = sum;
        }
    }
    U hash = 0;
    for (I m = 0; m < n * n; m++) {
        U bits;
        memcpy(&bits, &out[m], 8);
        hash = hash * 31 + bits;
    }
    return hash;
}
