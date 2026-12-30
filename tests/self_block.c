// Block-local IDs include the parameters and all earlier nodes.
typedef unsigned long word;
extern word insert(word *, word *, word *);
static word ctx[1], block[5], params, old_nodes, nodes, node;
static word calls, stop, reports, last_site;

word coil_native_len(word *array) {
    if (*ctx || calls) __builtin_trap();
    if (array == &params) return 4;
    if (array == &old_nodes) return 7;
    __builtin_trap();
}

word coil_native_cow_field(word *context, word *object, word slot) {
    if (context != ctx || *ctx || object != block || slot != 1 || calls) __builtin_trap();
    if (++calls == stop) *ctx = 2;
    else block[4] = (word)&nodes;
    return (word)object;
}

word coil_native_array_push(word *context, word *array, word *value) {
    if (context != ctx || *ctx || array != &nodes || value != &node || calls != 1) __builtin_trap();
    if (++calls == stop) *ctx = 2;
    else nodes = (word)value;
    return (word)array;
}

word panic(word *context, word reason, word site) {
    if (context != ctx || !*ctx || reason || (reports && site == last_site)) __builtin_trap();
    ++reports;
    last_site = site;
    return 0;
}

int main(void) {
    block[0] = 2;
    block[2] = 2 << 8;
    for (stop = 1; stop <= 3; ++stop) {
        calls = *ctx = nodes = 0;
        block[3] = (word)&params;
        block[4] = (word)&old_nodes;
        word result = insert(ctx, block, &node);
        if (stop <= 2) {
            if (result || calls != stop || reports != stop || nodes) return 1;
        } else if (result != 11 || calls != 2 || reports != 2 || nodes != (word)&node) return 2;
    }
    return 0;
}
