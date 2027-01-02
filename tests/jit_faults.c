// The real runtime of this system with a counter and an optional failure in front
// of every operation. testing/jit_lifetimes.coil drives both sides.
#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>

#define armature_jit_reserve real_reserve
#define armature_jit_publish real_publish
#define armature_jit_release real_release
#define armature_jit_register_frames real_register
#define armature_jit_deregister_frames real_deregister
#ifdef _WIN32
#include "../runtime/windows_jit.c"
#else
#include "../runtime/linux_jit.c"
#include "../runtime/linux_frames.c"
#endif
#undef armature_jit_reserve
#undef armature_jit_publish
#undef armature_jit_release
#undef armature_jit_register_frames
#undef armature_jit_deregister_frames

#define armature_jit_debug_alloc real_alloc
#define armature_jit_debug_add real_add
#define armature_jit_debug_remove real_remove
#ifdef _WIN32
/* Windows has no debugger interface for these images. Hold the buffer, so
 * that the loader's own steps and their order stay the same. */
static int64_t real_alloc(int64_t length) { return (int64_t)(uintptr_t)malloc((size_t)length); }
static int64_t real_add(int64_t address, int64_t length) { (void)length; return address; }
static int64_t real_remove(int64_t handle) { free((void *)(uintptr_t)handle); return 0; }
#else
#include "../runtime/linux_debug.c"
#endif
#undef armature_jit_debug_alloc
#undef armature_jit_debug_add
#undef armature_jit_debug_remove

enum { RESERVE, PUBLISH, REGISTER, ALLOC, ADD, REMOVE, DEREGISTER, RELEASE, OPERATIONS };
static int64_t armed[OPERATIONS], attempts[OPERATIONS], done[OPERATIONS];
static int64_t host_calls;

/* Fail the next count attempts. Error numbers start at 100 per operation. */
void fault_arm(int64_t op, int64_t count) { armed[op] = count; }
int64_t fault_attempts(int64_t op) { return attempts[op]; }

static int64_t fails(int op) {
    ++attempts[op];
    if (!armed[op]) return 0;
    --armed[op];
    return -(100 + op);
}

static int64_t record(int op, int64_t status) {
    if (status >= 0) ++done[op];
    return status;
}

/* Mappings, frame tables and debugger images that still exist. */
int64_t live_mappings(void) { return done[RESERVE] - done[RELEASE]; }
int64_t live_frames(void) { return done[REGISTER] - done[DEREGISTER]; }
int64_t live_symbols(void) { return done[ADD] - done[REMOVE]; }

int64_t armature_jit_reserve(int64_t size) {
    int64_t status = fails(RESERVE);
    return status ? status : record(RESERVE, real_reserve(size));
}

int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size) {
    int64_t status = fails(PUBLISH);
    return status ? status : record(PUBLISH, real_publish(base, ro, rw, size));
}

int64_t armature_jit_release(int64_t base, int64_t size) {
    int64_t status = fails(RELEASE);
    return status ? status : record(RELEASE, real_release(base, size));
}

int64_t armature_jit_register_frames(int64_t address) {
    int64_t status = fails(REGISTER);
    return status ? status : record(REGISTER, real_register(address));
}

int64_t armature_jit_deregister_frames(int64_t address) {
    int64_t status = fails(DEREGISTER);
    return status ? status : record(DEREGISTER, real_deregister(address));
}

int64_t armature_jit_debug_alloc(int64_t length) {
    int64_t status = fails(ALLOC);
    return status ? status : record(ALLOC, real_alloc(length));
}

int64_t armature_jit_debug_add(int64_t address, int64_t length) {
    int64_t status = fails(ADD);
    /* The contract consumes the buffer on failure as well. */
    if (status) free((void *)(uintptr_t)address);
    return status ? status : record(ADD, real_add(address, length));
}

int64_t armature_jit_debug_remove(int64_t handle) {
    int64_t status = fails(REMOVE);
    return status ? status : record(REMOVE, real_remove(handle));
}

/* The generated function calls back into the host. */
static int64_t twice(int64_t x) { ++host_calls; return x * 2; }
static int64_t triple(int64_t x) { ++host_calls; return x * 3; }
int64_t scale_address(int64_t factor) { return (int64_t)(intptr_t)(factor == 2 ? twice : triple); }
int64_t host_call_count(void) { return host_calls; }
int64_t invoke_word(int64_t address, int64_t x) {
    return ((int64_t (*)(int64_t))(intptr_t)address)(x);
}

/* The start of the function that the unwinder finds for an address. */
#ifdef _WIN32
int64_t unwind_owner(int64_t address) {
    DWORD64 image;
    PRUNTIME_FUNCTION row = RtlLookupFunctionEntry((DWORD64)address, &image, NULL);
    return row ? (int64_t)(image + row->BeginAddress) : 0;
}
#else
struct dwarf_eh_bases { void *tbase, *dbase, *func; };
extern const void *_Unwind_Find_FDE(const void *, struct dwarf_eh_bases *);
int64_t unwind_owner(int64_t address) {
    struct dwarf_eh_bases bases;
    if (!_Unwind_Find_FDE((const void *)(intptr_t)address, &bases)) return 0;
    return (int64_t)(intptr_t)bases.func;
}
#endif
