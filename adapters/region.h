#ifndef ARMATURE_REGION_H
#define ARMATURE_REGION_H

#include <stdint.h>

#if UINTPTR_MAX != UINT64_MAX
#error "The Coil region ABI requires 64-bit pointers"
#endif

/* Cursor over a caller-owned buffer. Each live region needs its own
 * cursor and storage. Reset only after all users and cleanups finish. */
struct arm_region {
    uintptr_t next, end;
};

/* A rejected buffer produces a disabled region. */
static inline struct arm_region arm_region_init(void *storage, uintptr_t bytes) {
    uintptr_t p = (uintptr_t)storage;
    struct arm_region region = {0, 0};
    if (p && !(p & 7) && bytes <= UINTPTR_MAX - p) {
        region.next = p;
        region.end = p + bytes;
    }
    return region;
}

#ifdef __cplusplus
extern "C" {
#endif

/* Emitted by armature-emit ARCH --region-runtime. Copy up to 16 fields
 * into a format 35 enum (kind 2). All referenced objects must live at
 * least as long as this region. A null result leaves the cursor intact. */
uintptr_t *arm_region_enum(struct arm_region *region, uintptr_t kind,
                           const uintptr_t *words, uintptr_t count, uintptr_t extra);

/* Reserve a format 35 class instance (kind 3). Pass NULL for words.
 * The low 32 bits of extra hold the type ID, the upper bits field kinds.
 * Up to 16 fields start at zero. Only for destructor-free classes whose
 * references stay valid throughout the region. Same failure rule as above. */
uintptr_t *arm_region_instance(struct arm_region *region, uintptr_t kind,
                               const uintptr_t *words, uintptr_t count, uintptr_t extra);

/* Release each nonzero instance reference in [start, end) and clear the
 * slot. Pass the original and final cursor, not the buffer capacity.
 * Enum fields are borrowed. Returns the release count, or UINTPTR_MAX
 * on invalid layout (earlier releases still stand). Keep the range live
 * and exclusive. The callback must return normally and leave it alone. */
typedef uintptr_t (*arm_region_rc)(void *context, uintptr_t handle, uintptr_t action);
uintptr_t arm_region_drain(uintptr_t start, uintptr_t end, void *context, arm_region_rc rc);

#ifdef __cplusplus
}
#endif
#endif
