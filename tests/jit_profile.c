// Simulate an RV64 loader without granting execute permission. Tests borrow
// addresses but never invoke instructions for a foreign machine.
#include "linux_jit.h"
#include "linux_frames.h"
#include <assert.h>
#include <string.h>

static _Alignas(4096) unsigned char page[4096];
static int64_t enabled, probes, reservations, live;

int64_t test_rvv_state(int64_t state) {
    enabled = state;
    return probes;
}

static int64_t machine = 243;
int64_t test_machine(int64_t id) { return machine = id; }
int64_t armature_jit_machine(void) { return machine; }
int64_t armature_jit_has_rvv(void) { ++probes; return enabled; }
static int64_t features;
int64_t test_features(int64_t mask) { return features = mask; }
int64_t armature_jit_features(void) { return features; }
int64_t armature_jit_page(void) { return sizeof(page); }
int64_t armature_jit_reserve(int64_t size) {
    assert(!live && size == sizeof(page));
    // First load must fail before reserving, second must have probed twice.
    if (!reservations++) assert(probes == 2 && enabled == 1);
    memset(page, 0, sizeof(page));
    live = 1;
    return (intptr_t)page;
}

int64_t armature_jit_publish(int64_t base, int64_t ro, int64_t rw, int64_t size) {
    assert(live && base == (intptr_t)page && ro == rw && rw == size && size == sizeof(page));
    return 0;
}

int64_t armature_jit_release(int64_t base, int64_t size) {
    assert(live && base == (intptr_t)page && size == sizeof(page));
    live = 0;
    return 0;
}

int64_t armature_jit_register_frames(int64_t address) { (void)address; return -1; }
int64_t armature_jit_deregister_frames(int64_t address) { (void)address; return -1; }
