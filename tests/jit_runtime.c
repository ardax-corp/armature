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

// Same observable update as above. A generated helper returns its incoming
// borrow through a block parameter. In the caller, both results depend on
// the temporary owner, so retain the final view before releasing its root.
static int64_t projected[] = {
    ARM_LOCAL_PROJECTION_HEADER(2, 5),
    ARM_OWNER, 2, ARM_BORROW, ARM_I64,  // update
    ARM_BORROW, 2, ARM_BORROW, ARM_I64, // view
    ARM_OWNER, 1, ARM_BORROW,
    ARM_I64, 1, ARM_BORROW,
    ARM_I64, 1, ARM_BORROW,
    ARM_VOID, 2, ARM_BORROW, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    1, 10,
    ARM_CALL, 2, 1, 0,             // 2: temporary owner
    ARM_CALL, 1, 2, 2, 1,          // 3: borrow rooted in 2
    ARM_CALL, 1, 2, 3, 1,          // 4: nested borrow rooted in 2
    ARM_CALL, 3, 1, 4,             // 5: length
    ARM_CALL, 4, 1, 3,             // 6: last element
    ARM_ADD, 5, 6, ARM_ADD, 7, 1,  // 8: length + last + delta
    ARM_CALL, 5, 2, 4, 8,
    ARM_CALL, 2, 1, 4,             // 10: independent handle
    ARM_CALL, 6, 1, 2,
    ARM_RETURN, 10,
    2, 0, ARM_JUMP, 1, 1, 0,
    1, ARM_BORROW, 0, ARM_RETURN, 0,
};

void *projected_program(void) { return projected; }
int64_t projected_words(void) { return sizeof(projected) / sizeof(*projected); }

// Return the view together with length + delta. The caller uses both
// fields after extraction, keeping the root until it has retained a copy.
static int64_t paired[] = {
    ARM_BORROW_RESULT_HEADER(2, 5),
    ARM_OWNER, 2, ARM_BORROW, ARM_I64, // update
    ARM_PAIR(ARM_BORROW, ARM_I64), 2, ARM_BORROW, ARM_I64, // view
    ARM_OWNER, 1, ARM_BORROW,
    ARM_I64, 1, ARM_BORROW,
    ARM_I64, 1, ARM_BORROW,
    ARM_VOID, 2, ARM_BORROW, ARM_I64,
    ARM_VOID, 1, ARM_OWNER,
    1, 9,
    ARM_CALL, 2, 1, 0,             // 2: temporary owner
    ARM_CALL, 1, 2, 2, 1,          // 3: view and increment
    ARM_FIELD, 3, 0,               // 4: borrow rooted in 2
    ARM_FIELD, 3, 1,               // 5: length + delta
    ARM_CALL, 4, 1, 4,             // 6: last element
    ARM_ADD, 6, 5,
    ARM_CALL, 5, 2, 4, 7,
    ARM_CALL, 2, 1, 4,             // 9: independently retained result
    ARM_CALL, 6, 1, 2,
    ARM_RETURN, 9,
    1, 3,
    ARM_CALL, 3, 1, 0,             // 2: length
    ARM_ADD, 2, 1,
    ARM_MAKE_PAIR, 0, 3,
    ARM_RETURN, 4,
};

void *paired_program(void) { return paired; }
int64_t paired_words(void) { return sizeof(paired) / sizeof(*paired); }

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
