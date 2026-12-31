#include "linux_frames.h"

#include <errno.h>

/* Keep strong references in a separate archive member. They pull the
 * registration machinery into static executables when frames are used. */
extern void __register_frame(void *);
extern void __deregister_frame(void *);

static int valid_address(int64_t address) {
    return address > 0 && (address & 3) == 0 && (uint64_t)address <= UINTPTR_MAX;
}

int64_t armature_jit_register_frames(int64_t address) {
    if (!valid_address(address)) return -EINVAL;
    __register_frame((void *)(uintptr_t)address);
    return 0;
}

int64_t armature_jit_deregister_frames(int64_t address) {
    if (!valid_address(address)) return -EINVAL;
    __deregister_frame((void *)(uintptr_t)address);
    return 0;
}
