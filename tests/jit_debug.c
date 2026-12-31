#include "linux_debug.h"

#include <assert.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

/* Read the public layout independently of the runtime's private handle. */
struct jit_code_entry {
    struct jit_code_entry *next_entry, *prev_entry;
    char *symfile_addr;
    uint64_t symfile_size;
};

struct jit_descriptor {
    uint32_t version, action_flag;
    struct jit_code_entry *relevant_entry, *first_entry;
};

extern struct jit_descriptor __jit_debug_descriptor;

static void check_list(const char *order) {
    const struct jit_descriptor *d = &__jit_debug_descriptor;
    assert(d->version == 1 && d->action_flag == 0 && !d->relevant_entry);
    const struct jit_code_entry *previous = NULL;
    for (const struct jit_code_entry *e = d->first_entry; e; e = e->next_entry) {
        assert(*order && e->prev_entry == previous);
        assert(e->symfile_size == 64u + (unsigned)*order);
        assert(e->symfile_addr[0] == *order && e->symfile_addr[e->symfile_size - 1] == *order);
        ++order;
        previous = e;
    }
    assert(!*order);
}

/* Content is opaque to the registry. GDB symbol lookup uses real ELF
 * images in the separate debugger integration test. */
static int64_t add(char tag) {
    int64_t length = 64 + tag;
    int64_t address = armature_jit_debug_alloc(length);
    assert(address > 0);
    memset((void *)(uintptr_t)address, tag, (size_t)length);
    int64_t handle = armature_jit_debug_add(address, length);
    assert(handle > 0);
    return handle;
}

struct worker {
    int64_t common;
    int64_t status;
};

static void *update(void *arg) {
    struct worker *w = arg;
    w->status = armature_jit_debug_remove(w->common);
    for (unsigned i = 0; i < 100; ++i) {
        int64_t one = add('X'), two = add('Y');
        assert(armature_jit_debug_remove(one) == 0);
        assert(armature_jit_debug_remove(two) == 0);
        assert(armature_jit_debug_remove(one) == -ENOENT);
    }
    return NULL;
}

int main(void) {
    check_list("");
    assert(armature_jit_debug_alloc(-1) == -EINVAL);
    assert(armature_jit_debug_alloc(0) == -EINVAL);
    assert(armature_jit_debug_add(0, 10) == -EINVAL);
    int64_t invalid = armature_jit_debug_alloc(64);
    assert(invalid > 0 && armature_jit_debug_add(invalid, 0) == -EINVAL);
    assert(armature_jit_debug_remove(0) == -EINVAL);
    assert(armature_jit_debug_remove(INT64_MAX) == -ENOENT);
    check_list("");

    int64_t a = add('A'), b = add('B'), c = add('C');
    check_list("CBA");
    assert(armature_jit_debug_remove(b) == 0);
    check_list("CA");
    int64_t d = add('D');
    assert(d != b && armature_jit_debug_remove(b) == -ENOENT);
    check_list("DCA");
    assert(armature_jit_debug_remove(a) == 0);
    check_list("DC");
    assert(armature_jit_debug_remove(d) == 0);
    check_list("C");

    pthread_t threads[4];
    struct worker args[4];
    int64_t common = add('S');
    for (unsigned i = 0; i < 4; ++i) {
        args[i].common = common;
        assert(pthread_create(&threads[i], NULL, update, &args[i]) == 0);
    }
    unsigned removed = 0;
    for (unsigned i = 0; i < 4; ++i) {
        assert(pthread_join(threads[i], NULL) == 0);
        if (args[i].status == 0) ++removed;
        else assert(args[i].status == -ENOENT);
    }
    assert(removed == 1);
    check_list("C");
    assert(armature_jit_debug_remove(c) == 0);
    check_list("");
    puts("Linux GDB JIT registry passed");
    return 0;
}
