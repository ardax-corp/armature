#ifndef ARMATURE_LINUX_DEBUG_H
#define ARMATURE_LINUX_DEBUG_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Allocate writable storage for a complete in-memory ELF symbol file.
 * Returns a positive address or negative errno. */
int64_t armature_jit_debug_alloc(int64_t length);

/* Pass a fresh malloc buffer exactly once, with its actual length. This
 * consumes it on both success and failure. Returns a positive registration
 * handle or negative errno. Registration does not copy or parse the ELF. */
int64_t armature_jit_debug_add(int64_t address, int64_t length);

/* Notify the debugger before unmapping the corresponding image. Returns
 * zero on removal or negative errno for an invalid or stale handle. */
int64_t armature_jit_debug_remove(int64_t handle);

#ifdef __cplusplus
}
#endif

#endif
