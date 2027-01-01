#ifndef ARMATURE_LINUX_JIT_H
#define ARMATURE_LINUX_JIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Linux little-endian ELF machine (62, 183, 243), or zero if unsupported. */
int64_t armature_jit_machine(void);
/* One only for Linux RV64 LP64D with V present and enabled on this thread.
 * Query again on each execution thread. Does not change vector policy. */
int64_t armature_jit_has_rvv(void);
/* Optional scalar instructions this process can execute, as the bits of
 * armature::features::Features: 1 Zba, 2 Zbb, 4 POPCNT, 8 LZCNT, 16 BMI1,
 * 32 BMI2, 64 LSE atomics. Zero when unknown or unsupported. */
int64_t armature_jit_features(void);
/* Native page size or negative errno. */
int64_t armature_jit_page(void);

/* Size must be a positive page multiple. Returns a positive address of
 * zero-filled, private RW storage, or negative errno. */
int64_t armature_jit_reserve(int64_t size);

/* Supply the exact live reservation from reserve. Offsets are page multiples,
 * 0 < ro <= rw <= size. Publish once after writing all code and data:
 * [0, ro) RX, [ro, rw) R, [rw, size) RW. Return zero or negative errno.
 * On failure permissions may have changed. Release the entire reservation.
 * The caller synchronizes publication and ensures no concurrent use or
 * writes during publication. */
int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size);

/* Release the exact original reservation only after all users have stopped.
 * Returns zero or negative errno. These primitives do not track ownership. */
int64_t armature_jit_release(int64_t base, int64_t size);

#ifdef __cplusplus
}
#endif

#endif
