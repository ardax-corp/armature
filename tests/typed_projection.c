// Build twice: first as the typed word producer, then as the object consumer.
#include <stdint.h>

#ifndef ARM_PROJECTION_RUN
#include "armature.h"
#include "typed.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>

static int64_t group[] = {
    ARM_BORROW_RESULT_HEADER(3, 3),
    ARM_BORROW, 2, ARM_BORROW, ARM_I32, // pick
    ARM_OWNER, 2, ARM_OWNER, ARM_I32,   // take
    ARM_PAIR(ARM_BORROW, ARM_OWNER), 1, ARM_BORROW, // peek_and_keep
    ARM_BORROW, 1, ARM_BORROW,           // child
    ARM_OWNER, 1, ARM_BORROW,            // retain
    ARM_VOID, 1, ARM_OWNER,              // release

    // pick: project a caller-backed borrow, forward it over either edge
    // and optionally return a deeper projection on the true path.
    3, 1, ARM_CALL, 3, 1, 0,
          ARM_BRANCH, 1, 1, 1, 2, 2, 1, 2,
       1, ARM_BORROW, 1, ARM_CALL, 3, 1, 0, ARM_RETURN, 1,
       1, ARM_BORROW, 0, ARM_RETURN, 0,

    // take: the view expires when the tree is dropped. The independently
    // retained sibling remains valid, even though both point to one node.
    1, 5, ARM_CALL, 0, 2, 0, 1,
          ARM_CALL, 2, 1, 2,
          ARM_FIELD, 3, 0,
          ARM_FIELD, 3, 1,
          ARM_CALL, 5, 1, 0,
          ARM_RETURN, 5,

    // peek_and_keep: project a child and retain a separate owner.
    1, 3, ARM_CALL, 3, 1, 0,
          ARM_CALL, 4, 1, 1,
          ARM_MAKE_PAIR, 1, 2,
          ARM_RETURN, 3,
};

int main(int argc, char **argv) {
    assert(argc == 3);
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    const char *symbols = "pick_node,take_node,peek_and_keep,child_node,retain_node,release_node";
    int flags = atoi(argv[2]);
    if (flags) flags |= ARM_TYPED_JOBS(2);
    coil_handle h = armature_compile_typed_v1(argv[1], symbols, group,
                                              sizeof(group) / sizeof(*group), flags);
    assert(h);
    int64_t n = armature_size_v1(h);
    if (n <= 0) {
        fprintf(stderr, "%s: %s\n", argv[1], armature_error_v1(h));
        return 1;
    }
    void *bytes = malloc(n);
    assert(bytes && armature_copy_v1(h, bytes, n) == n);
    assert(coil_handle_release(h));
    assert(!coil_runtime_panicked(runtime));
    coil_runtime_free(runtime);
    assert(fwrite(bytes, 1, n, stdout) == (size_t)n);
    free(bytes);
    return 0;
}

#else
// Four distinct handles. Each parent owns one reference to its child.
typedef struct Node {
    struct Node *child;
    int refs;
} Node;
struct pair { Node *view, *owner; };
extern struct pair peek_and_keep(Node *);
extern Node *pick_node(Node *, int32_t);
extern Node *take_node(Node *, int32_t);
static int reads, retains, drops;

Node *child_node(Node *parent) {
    if (parent->refs != 1 || !parent->child) __builtin_trap();
    ++reads;
    return parent->child;
}

Node *retain_node(Node *node) {
    if (node->refs != 1) __builtin_trap();
    ++retains;
    ++node->refs;
    return node;
}

void release_node(Node *node) {
    ++drops;
    while (node) {
        if (node->refs <= 0) __builtin_trap();
        if (--node->refs) break;
        node = node->child;
    }
}

int main(void) {
    Node nodes[4];
    for (int deep = 0; deep < 2; ++deep) {
        for (int i = 0; i < 4; ++i) {
            nodes[i].child = i < 3 ? nodes + i + 1 : 0;
            nodes[i].refs = 1;
        }
        struct pair result = peek_and_keep(nodes);
        if (result.view != nodes + 1 || result.owner != result.view || result.view->refs != 2) return 7;
        release_node(result.owner);
        if (result.view->refs != 1) return 8;
        reads = retains = drops = 0;
        if (pick_node(nodes, deep) != nodes + 1 + deep) return 1;
        if (reads != 1 + deep || retains || drops) return 2;
        Node *owner = take_node(nodes, deep);
        if (owner != nodes + 2 + deep) return 3;
        if (reads != 3 + 2 * deep || retains != 1 || drops != 1) return 4;
        for (int i = 0; i < 4; ++i) {
            if (nodes[i].refs != (i >= 2 + deep)) return 5;
        }
        release_node(owner);
        for (int i = 0; i < 4; ++i) {
            if (nodes[i].refs) return 6;
        }
    }
    return 0;
}
#endif
