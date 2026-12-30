// Execute Flow::send with a parameter and a local constant. Both facts
// start with the same bits, but only the parameter transfers an owner.
typedef unsigned long word;
#if defined(__clang__)
#define SEND "armature::simplify::Flow::send"
#else
#define SEND "\"armature::simplify::Flow::send\""
#endif
extern word send_edge(word *, word *, word *, word *, word *) __asm__(SEND);
#define CHECK(test) do { if (!(test)) __builtin_trap(); } while (0)
static word ctx[5], params = 1, nodes = 1, facts = 1, width = 1, i32;
static word args = 2, rows = 2, state = 2, pending, row = 2;
static word block[] = {2, 0, 2 << 8, (word)&params, (word)&nodes};
static word node[] = {3, 0, 2 << 8, (word)&width, 0};
static word flow[] = {2, 0, 3 << 8, (word)&rows, (word)&state, (word)&pending};
static word edge[] = {2, 0, 2 << 8, 1, (word)&args};
static word status, count, bits[2], present[2], reported, cleaned, fail, changes, pushes;
static word handles[] = {(word)&row, (word)&rows, (word)&args, (word)node,
                         (word)&width, (word)&facts, 1};
static word held[7], fact_keeps;

word coil_native_len(word *array) {
    CHECK(!*ctx);
    return *array;
}
word coil_native_index(word *c, word *array, word i) {
    CHECK(c == ctx && !*ctx && i < *array);
    if (array == &state) return status;
    if (array == &rows) return (word)&row;
    if (array == &nodes) return (word)node;
    CHECK(array == &args);
    return i;
}
word coil_native_lane_index(word *c, word *array, word i) {
    CHECK(c == ctx && !*ctx && i < *array);
    if (array == &facts) {
        ctx[4] = 1;
        return (word)&facts;
    }
    CHECK(array == &row);
    ctx[4] = present[i];
    return bits[i];
}
word coil_native_rc(word *c, word value, word action) {
    CHECK(c == ctx && !*ctx);
    for (word i = 0; i < 7; ++i) {
        if (value != handles[i]) continue;
        CHECK(action <= 1 && held[i] == action);
        held[i] = !action;
        if (i == 5 && !action) ++fact_keeps;
        return 0;
    }
    __builtin_trap();
}
word *coil_native_alloc(word *c, word kind, word data, word n, word tag) {
    CHECK(c == ctx && !*ctx && !data && !n && !tag);
    if (kind == 2) return &i32;
    CHECK(kind == 8);
    count = 0;
    return &row;
}
word coil_native_eq(word *c, word *a, word *b) {
    CHECK(c == ctx && !*ctx && a == &width && b == &i32 && held[4] && !held[3]);
    return *a == *b;
}
word coil_native_host(word *c, word id, word layout, word *a, word n) {
    CHECK(c == ctx && !*ctx && id == 113 && !layout && n == 2 && a[0] == (word)&row && a[1] == 2);
    return 0;
}
word coil_native_lane_push(word *c, word *array, word x, word y, word t, word p, word u) {
    CHECK(c == ctx && !*ctx && array == &row && count < 2 && !t && p == 2 && !u);
    CHECK(held[0] && held[2] && held[5] == !count && held[6] == !count);
    if (fail == count + 1) *ctx = 2;
    bits[count] = x;
    present[count++] = y;
    return (word)array;
}
word coil_native_lanes_to_words(word *c, word *array, word t, word p, word u) {
    CHECK(c == ctx && !*ctx && array == &row && !t && p == 2 && !u && count == 2);
    return (word)array;
}
word coil_native_cow_field(word *c, word *object, word slot) {
    CHECK(c == ctx && !*ctx && object == flow && slot < 3);
    return (word)object;
}
word coil_native_cow_index(word *c, word *array, word i) {
    CHECK(c == ctx && !*ctx && array == &rows && i == 1);
    return (word)&row;
}
word coil_native_lane_store(word *c, word *array, word i, word x, word y, word t, word p, word u) {
    CHECK(c == ctx && !*ctx && array == &row && i < 2 && !x && !y && !t && p == 2 && !u);
    CHECK(held[0] && !held[5] && !held[6]);
    ++changes;
    present[i] = bits[i] = 0;
    return 0;
}
word coil_native_array_push(word *c, word *array, word value) {
    CHECK(c == ctx && !*ctx && array == &pending && value == 1);
    ++pushes;
    return (word)array;
}
word coil_native_store_index(word *c, word *array, word i, word value) {
    CHECK(c == ctx && !*ctx && i == 1);
    if (array == &rows) CHECK(value == (word)&row && held[0] && held[1]);
    else {
        CHECK(array == &state && value == 1 && !held[0] && pushes);
        status = value;
    }
    return (word)array;
}
word panic(word *c, word reason, word site) {
    (void)site;
    CHECK(c == ctx && *ctx && !reason && fail && !reported++);
    return 0;
}
word queue_cleanup(word *c, word *words, word n) {
    CHECK(c == ctx && *ctx && reported && !cleaned++ && n == 4);
    CHECK(words[0] == (word)&row && words[1] == (word)&args);
    CHECK(words[2] == (fail == 1 ? (word)&facts : 0) && words[3] == (fail == 1));
    for (word i = 0; i < 7; ++i) held[i] = 0;
    return 0;
}
static void run(void) {
    CHECK(!send_edge(ctx, flow, block, &facts, edge));
    for (word i = 0; i < 7; ++i) CHECK(!held[i]);
}
int main(void) {
    node[4] = (word)&facts;
    run();
    if (status != 1 || pushes != 1 || count != 2 || fact_keeps != 1 ||
        bits[0] != node[4] || bits[1] != node[4] || !present[0] || !present[1]) return 1;
    status = 2;
    run();
    if (status != 2 || pushes != 1 || changes || fact_keeps != 2) return 2;
    node[4] = 123;
    run();
    if (status != 1 || pushes != 2 || changes != 1 || !present[0] || present[1]) return 3;
    bits[0] = 123;
    run();
    if (pushes != 2 || changes != 2 || present[0] || fact_keeps != 4) return 4;
    status = 0;
    for (fail = 1; fail <= 2; ++fail) {
        *ctx = reported = cleaned = 0;
        run();
        if (!reported || !cleaned || count != fail || pushes != 2) return 5;
    }
    return 0;
}
