#include "linux_debug.h"

#include <errno.h>
#include <pthread.h>
#include <stdlib.h>

/* GDB JIT interface v1. The debugger locates these two symbols by name
 * and reads this prefix directly, including when attaching to a live JIT. */
struct jit_code_entry {
    struct jit_code_entry *next_entry, *prev_entry;
    char *symfile_addr;
    uint64_t symfile_size;
};

struct jit_descriptor {
    uint32_t version, action_flag;
    struct jit_code_entry *relevant_entry, *first_entry;
};

enum { JIT_NOACTION, JIT_REGISTER_FN, JIT_UNREGISTER_FN };

__attribute__((visibility("default"), used))
struct jit_descriptor __jit_debug_descriptor = {1, JIT_NOACTION, NULL, NULL};

__attribute__((visibility("default"), used, noinline))
void __jit_debug_register_code(void) {
    /* GDB places a breakpoint here. Keep the call and the descriptor
     * writes visible even under whole-program optimization. */
    __asm__ __volatile__("" ::: "memory");
}

struct registration {
    struct jit_code_entry entry;
    int64_t handle;
};

static pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t next_handle = 1;

static void notify(struct jit_code_entry *entry, uint32_t action) {
    __jit_debug_descriptor.relevant_entry = entry;
    __jit_debug_descriptor.action_flag = action;
    __jit_debug_register_code();
    __jit_debug_descriptor.action_flag = JIT_NOACTION;
    __jit_debug_descriptor.relevant_entry = NULL;
}

int64_t armature_jit_debug_alloc(int64_t length) {
    if (length <= 0 || (uint64_t)length > SIZE_MAX) return -EINVAL;
    void *bytes = malloc((size_t)length);
    if (!bytes) return -ENOMEM;
    if ((uintptr_t)bytes > (uint64_t)(INT64_MAX - length)) {
        free(bytes);
        return -EOVERFLOW;
    }
    return (int64_t)(uintptr_t)bytes;
}

int64_t armature_jit_debug_add(int64_t address, int64_t length) {
    if (address <= 0 || (uint64_t)address > UINTPTR_MAX) return -EINVAL;
    char *bytes = (char *)(uintptr_t)address;
    if (length <= 0 || address > INT64_MAX - length) {
        free(bytes);
        return -EINVAL;
    }
    struct registration *node = malloc(sizeof *node);
    if (!node) {
        free(bytes);
        return -ENOMEM;
    }
    struct jit_code_entry *entry = &node->entry;
    entry->symfile_addr = bytes;
    entry->symfile_size = (uint64_t)length;
    int err = pthread_mutex_lock(&lock);
    if (err || next_handle > INT64_MAX) {
        if (!err) pthread_mutex_unlock(&lock);
        free(node);
        free(bytes);
        return err ? -err : -EOVERFLOW;
    }

    /* Never use a recycled address as a handle. Keep a local copy so no
     * access to the node is needed after dropping the lock. */
    int64_t handle = (int64_t)next_handle++;
    node->handle = handle;
    entry->prev_entry = NULL;
    entry->next_entry = __jit_debug_descriptor.first_entry;
    if (entry->next_entry) entry->next_entry->prev_entry = entry;
    __jit_debug_descriptor.first_entry = entry;
    notify(entry, JIT_REGISTER_FN);
    pthread_mutex_unlock(&lock);
    return handle;
}

int64_t armature_jit_debug_remove(int64_t handle) {
    if (handle <= 0) return -EINVAL;
    int err = pthread_mutex_lock(&lock);
    if (err) return -err;
    struct jit_code_entry *entry = __jit_debug_descriptor.first_entry;
    while (entry && ((struct registration *)entry)->handle != handle)
        entry = entry->next_entry;
    if (!entry) {
        pthread_mutex_unlock(&lock);
        return -ENOENT;
    }

    if (entry->next_entry) entry->next_entry->prev_entry = entry->prev_entry;
    if (entry->prev_entry) entry->prev_entry->next_entry = entry->next_entry;
    else __jit_debug_descriptor.first_entry = entry->next_entry;
    entry->next_entry = entry->prev_entry = NULL;
    notify(entry, JIT_UNREGISTER_FN);
    pthread_mutex_unlock(&lock);
    free(entry->symfile_addr);
    free((struct registration *)entry);
    return 0;
}
