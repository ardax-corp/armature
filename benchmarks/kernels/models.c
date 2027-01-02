// Linear algebra and the loops of model inference.
#include "kernel.h"

KERNEL F dot_f32(const F *a, const F *b, I n) {
    F sum = 0;
    for (I i = 0; i < n; i++) sum += a[i] * b[i];
    return sum;
}
RUN(dot_f32) { return bits(dot_f32(AT(F, 0), AT(F, 4096), n)); }

KERNEL void axpy_f32(F *out, const F *x, const F *y, F a, I n) {
    for (I i = 0; i < n; i++) out[i] = a * x[i] + y[i];
}
RUN(axpy_f32) { axpy_f32(AT(F, 8192), AT(F, 0), AT(F, 4096), 0.75f, n); return 0; }

KERNEL void matvec_f32(F *y, const F *a, const F *x, I n) {
    for (I i = 0; i < n; i++) {
        F sum = 0;
        for (I j = 0; j < n; j++) sum += a[i * n + j] * x[j];
        y[i] = sum;
    }
}
RUN(matvec_f32) { matvec_f32(AT(F, 20480), AT(F, 0), AT(F, 16384), n); return 0; }

KERNEL void matmul_f32(F *c, const F *a, const F *b, I n) {
    for (I i = 0; i < n; i++)
        for (I j = 0; j < n; j++) {
            F sum = 0;
            for (I k = 0; k < n; k++) sum += a[i * n + k] * b[k * n + j];
            c[i * n + j] = sum;
        }
}
RUN(matmul_f32) { matmul_f32(AT(F, 18432), AT(F, 0), AT(F, 9216), n); return 0; }

KERNEL void rmsnorm_f32(F *y, const F *x, I n) {
    F sum = 0;
    for (I i = 0; i < n; i++) sum += x[i] * x[i];
    F scale = 1.0f / __builtin_sqrtf(sum / (F)n + 0x1p-17f);
    for (I i = 0; i < n; i++) y[i] = x[i] * scale;
}
RUN(rmsnorm_f32) { rmsnorm_f32(AT(F, 4096), AT(F, 0), n); return 0; }

// exp(x) for -87 < x <= 0, as a client's own math routine.
KERNEL F exponential(F x) {
    int k = (int)(x * 0x1.715476p+0f - 0.5f);
    F r = x - (F)k * 0x1.62e430p-1f;
    F p = 0x1.111112p-7f;
    p = p * r + 0x1.555556p-5f;
    p = p * r + 0x1.555556p-3f;
    p = p * r + 0.5f;
    p = p * r + 1.0f;
    p = p * r + 1.0f;
    W scale = (W)(k + 127) << 23;
    F power;
    __builtin_memcpy(&power, &scale, 4);
    return p * power;
}

KERNEL void softmax_f32(F *y, const F *x, I n) {
    F top = x[0];
    for (I i = 1; i < n; i++) top = x[i] > top ? x[i] : top;
    F sum = 0;
    for (I i = 0; i < n; i++) {
        F e = exponential(x[i] - top);
        y[i] = e;
        sum += e;
    }
    F scale = 1.0f / sum;
    for (I i = 0; i < n; i++) y[i] *= scale;
}
RUN(softmax_f32) { softmax_f32(AT(F, 4096), AT(F, 0), n); return 0; }

KERNEL I argmax_f32(const F *x, I n) {
    I best = 0;
    F top = x[0];
    for (I i = 1; i < n; i++)
        if (x[i] > top) {
            top = x[i];
            best = i;
        }
    return best;
}
RUN(argmax_f32) { return (U)argmax_f32(AT(F, 0), n); }

KERNEL void relu_f32(F *y, const F *x, I n) {
    for (I i = 0; i < n; i++) y[i] = x[i] > 0 ? x[i] : 0;
}
RUN(relu_f32) { relu_f32(AT(F, 4096), AT(F, 0), n); return 0; }

KERNEL W dot_i8(const int8_t *a, const int8_t *b, I n) {
    W sum = 0;
    for (I i = 0; i < n; i++) sum += (W)(a[i] * b[i]);
    return sum;
}
RUN(dot_i8) { return dot_i8(AT(int8_t, 0), AT(int8_t, 4096), n); }

KERNEL void quantize_f32(int8_t *q, const F *x, F scale, I n) {
    for (I i = 0; i < n; i++) {
        F v = x[i] * scale;
        v = v < -127.0f ? -127.0f : v;
        v = v > 127.0f ? 127.0f : v;
        q[i] = (int8_t)(int)(v + (v < 0 ? -0.5f : 0.5f));
    }
}
RUN(quantize_f32) { quantize_f32(AT(int8_t, 4096), AT(F, 0), 20.0f, n); return 0; }

KERNEL void dequantize_i8(F *y, const int8_t *q, F scale, I n) {
    for (I i = 0; i < n; i++) y[i] = (F)q[i] * scale;
}
RUN(dequantize_i8) { dequantize_i8(AT(F, 4096), AT(int8_t, 0), 0.03125f, n); return 0; }

// One table row of 64 elements for each of n tokens.
KERNEL void table_rows_f32(F *out, const F *table, const W *tokens, I n) {
    for (I t = 0; t < n; t++) {
        const F *row = table + (I)tokens[t] * 64;
        for (I j = 0; j < 64; j++) out[t * 64 + j] = row[j];
    }
}
RUN(table_rows_f32) { table_rows_f32(AT(F, 12288), AT(F, 0), AT(W, 8192), n); return 0; }
