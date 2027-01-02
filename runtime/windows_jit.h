#ifndef ARMATURE_WINDOWS_JIT_H
#define ARMATURE_WINDOWS_JIT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Windows x64 and ARM64 host primitives. Errors are negative Win32 error codes.
 * The caller owns each mapping and serializes publication and retirement. */
int64_t armature_jit_machine(void); /* AMD64 (0x8664) or ARM64 (0xaa64) */
int64_t armature_jit_has_rvv(void); /* zero */
/* Optional scalar instructions this process can execute, as the bits of
 * armature::features::Features: 4 POPCNT, 8 LZCNT, 16 BMI1,
 * 32 BMI2, 64 ARM64 LSE. Zero when unknown. */
int64_t armature_jit_features(void);
int64_t armature_jit_page(void);

/* Return the address of a private, zero-filled RW reservation. Size must
 * be positive and a multiple of the native page size. */
int64_t armature_jit_reserve(int64_t size);

/* Publish once, after linking. All offsets must be page-aligned and
 * 0 < ro <= rw <= size. The result is RX text, R constants and unwind
 * metadata, then RW data. On error release the entire reservation. */
int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size);

/* Address points to the image planner's read-only Windows unwind header:
 * u32 record count, u32 header RVA, 8 bytes of shared x64 unwind data (reserved on ARM64), then
 * sorted RUNTIME_FUNCTION entries, then the UNWIND_INFO of functions that
 * save registers or have termination handlers. Entries are trusted,
 * image-relative and remain mapped at the same address until
 * deregistration succeeds.
 * Register before the first call. Deregister after the last frame exits. */
int64_t armature_jit_register_frames(int64_t address);
int64_t armature_jit_deregister_frames(int64_t address);

/* Pass the exact original base and size. No active calls, borrowed data
 * pointers or registered frame tables may remain. */
int64_t armature_jit_release(int64_t base, int64_t size);

#ifdef __cplusplus
}
#endif

#endif
