#include "workload.h"

SEPARATE U multiply(I n, const float *left, float *out, const float *right) {
    while (n) {
        *out++ = *left * *right + *left;
        left++;
        right++;
        n--;
    }
    return (U)out;
}

SEPARATE float dot(I n, const float *left, const float *right, float sum) {
    while (n > 0) {
        n--;
        sum = sum + left[n] * right[n];
    }
    return sum;
}

SEPARATE U reduce(U x, I n, const U *p) {
    while (n) {
        x ^= *p++;
        n--;
    }
    return x;
}

U run(void *data, I n) {
    char *bytes = data;
    float *right = (float *)(bytes + 1024), *out = (float *)(bytes + 2048);
    multiply(n, data, out, right);
    float sum = dot(n, out, right, 1.0f);
    uint32_t bits;
    memcpy(&bits, &sum, 4);
    return reduce(bits, (U)n >> 1, (U *)out);
}
