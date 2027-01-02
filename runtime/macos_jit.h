#ifndef ARMATURE_MACOS_JIT_H
#define ARMATURE_MACOS_JIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Intel and Apple Silicon hosts from macOS 11. A process with the hardened
 * runtime needs the entitlement com.apple.security.cs.allow-jit, see
 * macos_jit.entitlements. Errors are negative errno values. The caller owns
 * each reservation and serializes its publication, use and retirement. */
int64_t armature_jit_machine(void); /* Mach CPU type, or zero if unsupported */
int64_t armature_jit_has_rvv(void); /* zero */
/* Optional scalar instructions this process can execute, as the bits of
 * armature::features::Features: 4 POPCNT, 8 LZCNT, 16 BMI1,
 * 32 BMI2, 64 LSE atomics. Zero when unknown. */
int64_t armature_jit_features(void);
int64_t armature_jit_page(void);

/* Return a positive address for private zero-filled RW pages of a MAP_JIT
 * mapping. Fails under the hardened runtime without the entitlement. */
int64_t armature_jit_reserve(int64_t size);

/* Publish once. Pass page multiples with 0 < ro <= rw <= size.
 * Final permissions are RX text, R constants and frames, then RW data.
 * If this fails, release the mapping without executing it. */
int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size);

/* Address is the first CIE in a trusted read-only Armature .eh_frame
 * sequence, including a zero length terminator. Register before calling
 * any entry. Deregister at the same address after all frames and stack
 * walks have finished, while the table and code are still mapped. */
int64_t armature_jit_register_frames(int64_t address);
int64_t armature_jit_deregister_frames(int64_t address);

/* Pass the original base and size after retiring all borrowed pointers
 * and deregistering any frame table. */
int64_t armature_jit_release(int64_t base, int64_t size);

#ifdef __cplusplus
}
#endif

#endif
