// Only the public Coil embedding API sees History's handles. The generated
// entry borrows one and returns a separately releasable alias.
#include "jit_values.h"
#include "typed.h"
#include <assert.h>

static int64_t program[] = {
    ARM_HANDLE_HEADER(2, 5),
    ARM_OWNER, 2, ARM_BORROW, ARM_I64, // update
    ARM_OWNER, 2, ARM_BORROW, ARM_I64,
    ARM_OWNER, 1, ARM_BORROW,
    ARM_I64, 1, ARM_BORROW,
    ARM_I64, 1, ARM_BORROW,
    ARM_VOID, 2, ARM_BORROW, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    1, 1,
    ARM_CALL, 1, 2, 0, 1,          // word 33: update delegates to apply_update
    ARM_RETURN, 2,
    1, 8,
    ARM_CALL, 2, 1, 0,             // word 42: temporary owner
    ARM_CALL, 3, 1, 2,             // 3: length
    ARM_CALL, 4, 1, 2,             // 4: last element
    ARM_ADD, 3, 4, ARM_ADD, 5, 1,  // 6: last + length + delta
    ARM_CALL, 5, 2, 2, 6,
    ARM_CALL, 2, 1, 2,             // 8: returned owner
    ARM_CALL, 6, 1, 2,
    ARM_RETURN, 8,
};

void *history_program(void) { return program; }
int64_t history_words(void) { return sizeof(program) / sizeof(*program); }

static void release(coil_handle handle) {
    assert(coil_handle_release(handle));
}

int64_t history_import(int64_t index) {
    switch (index) {
    case 1: return (intptr_t)history_retain;
    case 2: return (intptr_t)history_length;
    case 3: return (intptr_t)history_last;
    case 4: return (intptr_t)history_append;
    case 5: return (intptr_t)release;
    default: return 0;
    }
}

int64_t check_history(int64_t address) {
    typedef coil_handle (*Update)(coil_handle, int64_t);
    Update update = (Update)(intptr_t)address;
    coil_runtime *rt = coil_runtime_new();
    assert(rt);
    coil_stats warm, stats;
    for (int round = 0; round < 16; ++round) {
        int64_t expected = INT64_C(0x100000001) + round;
        coil_handle live = history_new(expected);
        assert(live);
        for (int n = 1; n <= 16; ++n) {
            int64_t delta = n % 2 ? 37 : -41;
            coil_handle next = update(live, delta);
            assert(next && next != live && !coil_runtime_panicked(rt));
            expected += n + delta;
            // Mutation through the temporary owner is visible through
            // the original borrow. The temporary handle is already gone.
            coil_runtime_stats(rt, &stats);
            assert(stats.handles == 2 && history_last(live) == expected);
            release(live);
            live = next;
            assert(history_length(live) == n + 1 && history_last(live) == expected);
            assert(history_destroyed() == round);
        }
        release(live);
        coil_runtime_collect(rt);
        assert(history_destroyed() == round + 1 && !coil_runtime_panicked(rt));
        coil_runtime_stats(rt, &stats);
        assert(!stats.handles);
        if (!round) warm = stats;
        assert(stats.live_objects <= warm.live_objects && stats.heap_bytes <= warm.heap_bytes);
    }
    coil_runtime_free(rt);
    return 1;
}
