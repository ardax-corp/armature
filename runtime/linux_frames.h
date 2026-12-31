#ifndef ARMATURE_LINUX_FRAMES_H
#define ARMATURE_LINUX_FRAMES_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Libgcc registration for one trusted, relocated .eh_frame table with a
 * terminating zero length. Address is the first CIE, not the first FDE.
 * Keep all bytes mapped and immutable between registration and removal.
 * Register once before execution and deregister once, with no active frames
 * or concurrent users, before unmapping the image. Zero indicates success,
 * negative errno an invalid argument. Libgcc itself reports no status. */
int64_t armature_jit_register_frames(int64_t address);
int64_t armature_jit_deregister_frames(int64_t address);

#ifdef __cplusplus
}
#endif

#endif
