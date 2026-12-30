// Exercise the archive's actual SSA builder. Every detach returns new
// storage so using an earlier borrow for the next operation is observable.
typedef unsigned long word;
#if defined(__clang__)
extern word push(word *, word *, word *) __asm__("armature::ssa::Builder::push");
#else
extern word push(word *, word *, word *) __asm__("\"armature::ssa::Builder::push\"");
#endif

static word ctx[1], builder[5], block[5], node, old_blocks, blocks, nodes;
static word calls, stop, reports, last_site;

static int step(word *context) {
    if (context != ctx || *ctx) __builtin_trap();
    if (++calls != stop) return 1;
    *ctx = 2;
    return 0;
}

word coil_native_len(word *array) {
    if (*ctx || (array != &old_blocks && array != &blocks)) __builtin_trap();
    return 3;
}

word coil_native_cow_field(word *context, word *object, word slot) {
    if (slot == 0 && object == builder) {
        if (step(context)) builder[3] = (word)&blocks;
    } else if (slot == 1 && object == block) {
        if (step(context)) block[4] = (word)&nodes;
    } else __builtin_trap();
    return (word)object;
}

word coil_native_cow_index(word *context, word *array, word index) {
    if (array != &blocks || index != 2) __builtin_trap();
    if (step(context)) blocks = (word)block;
    return blocks;
}

word coil_native_index(word *context, word *array, word index) {
    if (context != ctx || *ctx || array != &blocks || index != 2) __builtin_trap();
    return blocks;
}

word coil_native_array_push(word *context, word *array, word *value) {
    if (array != &nodes || value != &node) __builtin_trap();
    if (step(context)) nodes = (word)value;
    return (word)array;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || !*ctx || reason || (reports && site == last_site)) __builtin_trap();
    ++reports;
    last_site = site;
    return 0;
}

int main(void) {
    builder[0] = block[0] = 2;
    builder[2] = block[2] = 2 << 8;
    for (stop = 1; stop <= 5; ++stop) {
        calls = *ctx = blocks = nodes = block[4] = 0;
        builder[3] = (word)&old_blocks;
        builder[4] = 91;
        word result = push(ctx, builder, &node);
        if (stop <= 4) {
            if (result || calls != stop || reports != stop || nodes || builder[4] != 91) return 1;
        } else if (result != 91 || calls != 4 || reports != 4 ||
                   nodes != (word)&node || builder[4] != 92) return 2;
    }
    return 0;
}
