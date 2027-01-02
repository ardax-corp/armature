// Images, sound and other signals.
#include "kernel.h"

KERNEL U sad_u8(const B *a, const B *b, I n) {
    U sum = 0;
    for (I i = 0; i < n; i++) {
        int d = a[i] - b[i];
        sum += (U)(I)(d < 0 ? -d : d);
    }
    return sum;
}
RUN(sad_u8) { return sad_u8(AT(B, 0), AT(B, 4096), n); }

KERNEL void blend_u8(B *out, const B *a, const B *b, W weight, I n) {
    for (I i = 0; i < n; i++) out[i] = (B)((a[i] * weight + b[i] * (256 - weight)) >> 8);
}
RUN(blend_u8) { blend_u8(AT(B, 8192), AT(B, 0), AT(B, 4096), 77, n); return 0; }

KERNEL void gray_u8(B *out, const B *rgb, I n) {
    for (I i = 0; i < n; i++)
        out[i] = (B)((77u * rgb[i * 3] + 150u * rgb[i * 3 + 1] + 29u * rgb[i * 3 + 2]) >> 8);
}
RUN(gray_u8) { gray_u8(AT(B, 4096), AT(B, 0), n); return 0; }

KERNEL void stencil_f32(F *out, const F *x, I n) {
    for (I i = 1; i < n - 1; i++) out[i] = (x[i - 1] + x[i] + x[i + 1]) * 0.25f;
}
RUN(stencil_f32) { stencil_f32(AT(F, 4096), AT(F, 0), n); return 0; }

KERNEL void blur_u8(B *out, const B *p, I n) {
    for (I i = 1; i < n - 1; i++) out[i] = (B)(((W)p[i - 1] + p[i] * 2u + p[i + 1] + 2) >> 2);
}
RUN(blur_u8) { blur_u8(AT(B, 4096), AT(B, 0), n); return 0; }

// Eight coefficients for each of n results.
KERNEL void fir_f32(F *y, const F *x, const F *h, I n) {
    for (I i = 0; i < n; i++) {
        F sum = 0;
        for (I k = 0; k < 8; k++) sum += x[i + k] * h[k];
        y[i] = sum;
    }
}
RUN(fir_f32) { fir_f32(AT(F, 8192), AT(F, 0), AT(F, 4096), n); return 0; }

KERNEL void saturating_add_u8(B *out, const B *a, const B *b, I n) {
    for (I i = 0; i < n; i++) {
        W sum = (W)a[i] + b[i];
        out[i] = (B)(sum > 255 ? 255 : sum);
    }
}
RUN(saturating_add_u8) { saturating_add_u8(AT(B, 8192), AT(B, 0), AT(B, 4096), n); return 0; }

KERNEL void clip_f32(F *out, const F *x, F low, F high, I n) {
    for (I i = 0; i < n; i++) {
        F v = x[i] < low ? low : x[i];
        out[i] = v > high ? high : v;
    }
}
RUN(clip_f32) { clip_f32(AT(F, 4096), AT(F, 0), -1.0f, 1.0f, n); return 0; }

// Add two sounds and keep the sum within 16 bits.
KERNEL void mix_i16(int16_t *out, const int16_t *a, const int16_t *b, I n) {
    for (I i = 0; i < n; i++) {
        int sum = a[i] + b[i];
        sum = sum < -32768 ? -32768 : sum;
        out[i] = (int16_t)(sum > 32767 ? 32767 : sum);
    }
}
RUN(mix_i16) { mix_i16(AT(int16_t, 8192), AT(int16_t, 0), AT(int16_t, 4096), n); return 0; }

KERNEL W max_i32(const int32_t *p, I n) {
    int32_t top = p[0];
    for (I i = 1; i < n; i++) top = p[i] > top ? p[i] : top;
    return (W)top;
}
RUN(max_i32) { return max_i32(AT(int32_t, 0), n); }

// Squared magnitudes of complex numbers stored as pairs.
KERNEL void power_f32(F *out, const F *z, I n) {
    for (I i = 0; i < n; i++) {
        F re = z[i * 2], im = z[i * 2 + 1];
        out[i] = re * re + im * im;
    }
}
RUN(power_f32) { power_f32(AT(F, 8192), AT(F, 0), n); return 0; }
