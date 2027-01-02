// Random programs over every kind of owned handle in the typed profile. An
// interpreter of the same program says what the host should see. The linked
// functions run with each host call failing in turn: it throws, returns zero
// or returns a number that fails a later overflow or bounds check.
// Build once with -DPRODUCER to emit the object and once to run it.
#ifdef PRODUCER
#include "armature.h"
#endif
#include "typed.h"
#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <string>
#include <utility>
#include <vector>

using Word = std::int64_t;
enum { FUNCTIONS = 48, MAX_BLOCKS = 24 };

// Symbols of the host functions follow the definitions in this order.
enum Import { Open, Read, Take, Copy, Release, TryOpen, TrySwap, TryJoin, OpenPair, OpenItem, TakePair,
              View, Peek, ReadTwo, ReadTake, Report, IMPORTS };

// One word per role. A pair holds both fields.
struct Role { int kind, first = 0, second = 0; };
struct Signature { Role result; std::vector<Role> params; };
static const Role Number{ARM_I64}, Owner{ARM_OWNER}, Borrow{ARM_BORROW}, Try{ARM_TRY_OWNER}, Kept{ARM_ON_SUCCESS},
    Void{ARM_VOID}, Owners{7, ARM_OWNER, ARM_OWNER}, Item{7, ARM_I64, ARM_OWNER},
    Views{7, ARM_BORROW, ARM_BORROW}, Mixed{7, ARM_BORROW, ARM_OWNER};
static const Signature imports[] = {
    {Owner, {Number}}, {Number, {Borrow, Number}}, {Number, {Owner}}, {Owner, {Borrow}}, {Void, {Owner}},
    {Try, {Number}}, {Try, {Kept, Number}}, {Try, {Kept, Owner, Borrow}}, {Owners, {Number}}, {Item, {Number}},
    {Number, {Owners}}, {Borrow, {Borrow}}, {Mixed, {Borrow}}, {Number, {Views}}, {Number, {Mixed}},
    {Number, {Number, Number}},
};

// op is a typed opcode. Call names a symbol, Indirect a signature. Field
// keeps its role in c, Make pair a mask of the fields that move in a.
struct Node { int op; Word a = 0, b = 0, c = 0; std::vector<int> args = {}; };
struct Edge { int target = 0; std::vector<int> args = {}; };
struct Block { std::vector<Role> params; std::vector<Node> nodes; int exit = 0, value = 0; Edge yes, no; };
struct Function { Signature signature; std::vector<Block> blocks; };

// Without unwind tables nothing throws and no check can fail.
static bool unwind;
static std::uint64_t seed;
static unsigned next(unsigned n) {
    seed ^= seed << 13;
    seed ^= seed >> 7;
    seed ^= seed << 17;
    return (unsigned)(seed >> 20) % n;
}

// Builds one function. live lists the handles that the current block holds.
struct Builder {
    struct Handle { int id, kind; };
    const std::vector<Function> &group;
    int index;
    Function &f;
    int block = 0, ids = 0, x = 0, callback = 0, acc = 0, site = 0;
    bool committed = false;
    std::vector<Handle> live;

    Builder(const std::vector<Function> &g, int i, Function &out) : group(g), index(i), f(out) {}

    int push(Node n) {
        f.blocks[block].nodes.push_back(std::move(n));
        return ids++;
    }
    int number(Word n) { return push({ARM_CONST, n}); }
    int call(int symbol, std::vector<int> args) { return push({ARM_CALL, symbol, 0, 0, std::move(args)}); }
    int host(Import i, std::vector<int> args) { return call(FUNCTIONS + i, std::move(args)); }

    // Pick a handle whose kind is in the mask, or -1.
    int pick(unsigned mask) {
        std::vector<int> found;
        for (size_t i = 0; i < live.size(); ++i)
            if (mask >> live[i].kind & 1) found.push_back((int)i);
        return found.empty() ? -1 : found[next((unsigned)found.size())];
    }
    int take(int at) {
        int id = live[at].id;
        live.erase(live.begin() + at);
        return id;
    }
    static constexpr unsigned owners = 1u << ARM_OWNER, any = 1u << ARM_OWNER | 1u << ARM_BORROW | 1u << ARM_ON_SUCCESS;

    // Open a block that receives the numbers and all given handles.
    Edge enter(const std::vector<Handle> &handles) {
        Edge e{(int)f.blocks.size(), {x, callback, acc}};
        Block b;
        b.params = {Number, Number, Number};
        for (Handle h : handles) {
            e.args.push_back(h.id);
            b.params.push_back({h.kind});
        }
        f.blocks.push_back(std::move(b));
        return e;
    }
    void move(int target, const std::vector<Handle> &handles) {
        block = target;
        x = 0, callback = 1, acc = 2, ids = 3;
        live.clear();
        for (Handle h : handles) live.push_back({ids++, h.kind});
    }
    Builder fork() const { return *this; }
    void end(int kind, int value = 0) {
        f.blocks[block].exit = kind;
        f.blocks[block].value = value;
    }

    void drop_all() {
        while (true) {
            int at = pick(owners);
            if (at < 0) return;
            host(Release, {take(at)});
        }
    }

    void finish() {
        int kind = f.signature.result.kind;
        if (!committed)
            while (pick(owners) >= 0 && next(4) == 0) acc = host(Take, {take(pick(owners))});
        if (kind == ARM_I64) {
            drop_all();
            return end(ARM_RETURN, acc);
        }
        int kept = pick(1u << ARM_ON_SUCCESS);
        if (kind == ARM_TRY_OWNER && !committed && next(2)) {
            drop_all();
            return end(ARM_RETURN_FAILURE);
        }
        if (kept >= 0 && next(2)) {
            int id = take(kept);
            drop_all();
            return end(ARM_RETURN, id);
        }
        int at = pick(owners), id = at < 0 ? host(Open, {acc}) : take(at);
        if (kept >= 0) host(Release, {take(pick(1u << ARM_ON_SUCCESS))});
        drop_all();
        end(ARM_RETURN, id);
    }

    // End the block with a fallible call. The failure path gets few steps.
    void attempt(int symbol, std::vector<int> args, std::vector<Handle> failed, bool commits, int steps) {
        int result = call(symbol, std::move(args));
        std::vector<Handle> succeeded = live;
        succeeded.insert(succeeded.begin() + next((unsigned)succeeded.size() + 1), {result, ARM_OWNER});
        Edge yes = enter(succeeded), no = enter(failed);
        end(ARM_CHECK_OWNER);
        f.blocks[block].yes = yes, f.blocks[block].no = no;
        Builder other = fork();
        other.move(no.target, failed);
        other.build(next(3));
        move(yes.target, succeeded);
        committed |= commits;
        build(committed ? 0 : steps);
    }

    void fallible(int steps) {
        std::vector<Handle> before = live;
        int at = pick(owners | 1u << ARM_ON_SUCCESS);
        unsigned kind = next(3);
        if (at < 0 || kind == 0) return attempt(FUNCTIONS + TryOpen, {acc}, before, false, steps);
        bool commits = live[at].kind == ARM_ON_SUCCESS;
        int original = take(at), temporary = pick(owners), lent = -1;
        if (kind == 2 && temporary >= 0) {
            int moved = live[temporary].id;
            lent = pick(any & ~(1u << ARM_ON_SUCCESS));
            if (lent == temporary) lent = -1;
            int borrowed = lent < 0 ? -1 : live[lent].id;
            if (borrowed >= 0) {
                take(temporary);
                before.erase(std::find_if(before.begin(), before.end(), [&](Handle h) { return h.id == moved; }));
                return attempt(FUNCTIONS + TryJoin, {original, moved, borrowed}, before, commits, steps);
            }
        }
        attempt(FUNCTIONS + TrySwap, {original, acc}, before, commits, steps);
    }

    // Call a later definition, so that the group has no recursion.
    void nested(int steps) {
        if (index + 1 == FUNCTIONS) return fallible(steps);
        int symbol = index + 1 + (int)next(std::min(6, FUNCTIONS - index - 1));
        const Signature &s = group[symbol].signature;
        std::vector<Handle> before = live;
        std::vector<int> args = {acc, callback}, packed;
        bool commits = false;
        // A handle is either lent or moved by one call, never both.
        std::vector<int> lent, moved;
        for (size_t i = 2; i < s.params.size(); ++i) {
            int kind = s.params[i].kind, count = kind == 7 ? 2 : 1;
            for (int k = 0; k < count; ++k) {
                unsigned mask = kind == ARM_BORROW ? any : kind == ARM_ON_SUCCESS ? owners | 1u << kind : owners;
                int at = pick(mask);
                bool taken = at >= 0 && std::count(lent.begin(), lent.end(), live[at].id);
                if (at < 0 || (kind != ARM_BORROW && taken)) {
                    // Make a fresh owner. It stays live across the call if lent.
                    int id = host(Open, {x});
                    live.push_back({id, ARM_OWNER});
                    before.push_back({id, ARM_OWNER});
                    at = (int)live.size() - 1;
                }
                int id = live[at].id;
                if (kind == ARM_BORROW) lent.push_back(id);
                else {
                    commits |= live[at].kind == ARM_ON_SUCCESS;
                    take(at);
                    if (kind != ARM_ON_SUCCESS) moved.push_back(id);
                }
                (kind == 7 ? packed : args).push_back(id);
            }
        }
        // Packs must directly precede the transfer.
        if (!packed.empty()) args.push_back(push({ARM_MAKE_PAIR, 3, 0, 0, packed}));
        for (int id : moved)
            before.erase(std::find_if(before.begin(), before.end(), [&](Handle h) { return h.id == id; }));
        if (s.result.kind == ARM_TRY_OWNER) return attempt(symbol, args, before, commits, steps);
        int result = call(symbol, args);
        if (s.result.kind == ARM_I64) acc = result;
        else live.push_back({result, ARM_OWNER});
        build(steps);
    }

    // Two arms. One of them may replace an owner before both meet again.
    void diamond(int steps) {
        int bit = push({ARM_TO_BOOL, acc});
        Edge yes = enter(live), no = enter(live);
        end(ARM_BRANCH, bit);
        f.blocks[block].yes = yes, f.blocks[block].no = no;
        Builder other = fork();
        other.move(no.target, live);
        if (next(2)) {
            other.build(next(3));
            move(yes.target, std::vector<Handle>(live));
            return build(steps);
        }
        other.replace();
        move(yes.target, std::vector<Handle>(live));
        if (pick(any) >= 0) acc = host(Read, {live[pick(any)].id, x});
        Edge join = enter(live);
        end(ARM_JUMP);
        f.blocks[block].yes = join;
        other.end(ARM_JUMP);
        other.f.blocks[other.block].yes = other.edge(join.target);
        move(join.target, std::vector<Handle>(live));
        build(steps);
    }
    Edge edge(int target) const {
        Edge e{target, {x, callback, acc}};
        for (Handle h : live) e.args.push_back(h.id);
        return e;
    }
    void replace() {
        int at = pick(owners);
        if (at < 0) return;
        int fresh = next(2) ? host(Open, {acc}) : host(Copy, {live[at].id});
        if (next(2)) host(Release, {live[at].id});
        else acc = host(Take, {live[at].id});
        live[at].id = fresh;
    }

    // Replace owners while a counter in x runs down to zero.
    void loop(int steps) {
        x = number(1 + next(3));
        Edge start = enter(live);
        end(ARM_JUMP);
        f.blocks[block].yes = start;
        move(start.target, std::vector<Handle>(live));
        int head = block, more = push({ARM_TO_BOOL, x});
        Edge body = enter(live), done = enter(live);
        end(ARM_BRANCH, more);
        f.blocks[block].yes = body, f.blocks[block].no = done;
        Builder inner = fork();
        inner.move(body.target, live);
        for (unsigned n = 1 + next(2); n; --n) inner.replace();
        int temporary = inner.host(Open, {inner.x});
        inner.check();
        inner.acc = inner.host(Read, {temporary, inner.acc});
        inner.host(Release, {temporary});
        int one = inner.number(1);
        inner.x = inner.push({ARM_SUB, inner.x, one});
        inner.end(ARM_JUMP);
        inner.f.blocks[inner.block].yes = inner.edge(head);
        move(done.target, std::vector<Handle>(live));
        build(steps);
    }

    void check() {
        if (!unwind) return;
        int other = number(next(2) ? 1 : 1000);
        acc = push({ARM_CHECKED, next(2) ? ARM_ADD : ARM_BOUNDS, 1000 * (index + 1) + block * 32 + site++, 0, {acc, other}});
    }

    // Views of a local owner end with this block, or earlier with the owner.
    // A view of the caller's borrow can be kept.
    void views() {
        int at = pick(any);
        if (at < 0) return;
        Handle source = live[at];
        int view = host(View, {source.id});
        if (next(2)) view = host(View, {view});
        switch (next(5)) {
        case 0: live.push_back({host(Copy, {view}), ARM_OWNER}); break;
        case 1: {
            int pair = host(Peek, {view});
            view = push({ARM_FIELD, pair, 0, ARM_BORROW});
            live.push_back({push({ARM_FIELD, pair, 1, ARM_OWNER}), ARM_OWNER});
            break;
        }
        case 2: {
            // Lend two fields, maybe of the same object.
            int other = live[pick(any)].id;
            acc = host(ReadTwo, {push({ARM_MAKE_PAIR, 0, 0, 0, {view, other}})});
            break;
        }
        case 3:
            // Lend one field and move the other.
            at = pick(owners);
            if (at >= 0 && live[at].id != source.id) {
                int moved = take(at);
                acc = host(ReadTake, {push({ARM_MAKE_PAIR, 2, 0, 0, {view, moved}})});
            }
            break;
        default: check(); break;
        }
        acc = host(Read, {view, acc});
        if (source.kind == ARM_BORROW) live.push_back({view, ARM_BORROW});
    }

    void build(int steps) {
        if (steps <= 0 || committed) return finish();
        bool room = f.blocks.size() + 8 < MAX_BLOCKS;
        int at;
        switch (next(room ? 18 : 13)) {
        case 0: live.push_back({host(Open, {acc}), ARM_OWNER}); break;
        case 1: case 2:
            if ((at = pick(any)) >= 0) acc = host(Read, {live[at].id, acc});
            break;
        case 3:
            if ((at = pick(owners)) >= 0) acc = host(Take, {take(at)});
            break;
        case 4:
            // The same function through a pointer.
            if ((at = pick(owners)) >= 0) acc = push({ARM_INDIRECT, FUNCTIONS + Take, callback, 0, {take(at)}});
            break;
        case 5:
            if ((at = pick(any)) >= 0) live.push_back({host(Copy, {live[at].id}), ARM_OWNER});
            break;
        case 6:
            if ((at = pick(owners)) >= 0) host(Release, {take(at)});
            break;
        case 7: {
            bool both = next(2);
            int pair = host(both ? OpenPair : OpenItem, {acc});
            int first = push({ARM_FIELD, pair, 0, both ? Owner.kind : Number.kind});
            int second = push({ARM_FIELD, pair, 1, ARM_OWNER});
            if (both) live.push_back({first, ARM_OWNER});
            else acc = first;
            live.push_back({second, ARM_OWNER});
            break;
        }
        case 8: {
            if ((at = pick(owners)) < 0) break;
            int first = take(at);
            if ((at = pick(owners)) < 0) {
                live.push_back({first, ARM_OWNER});
                break;
            }
            int second = take(at);
            acc = host(TakePair, {push({ARM_MAKE_PAIR, 3, 0, 0, {first, second}})});
            break;
        }
        case 9: case 10: check(); break;
        case 11: case 12: views(); break;
        case 13: return fallible(steps - 1);
        case 14: case 15: return nested(steps - 1);
        case 16: return diamond(steps - 1);
        default: return loop(steps - 1);
        }
        build(steps - 1);
    }

    void start() {
        f.blocks.emplace_back();
        x = acc = 0, callback = 1;
        ids = (int)f.signature.params.size();
        for (size_t i = 2; i < f.signature.params.size(); ++i) {
            Role r = f.signature.params[i];
            if (r.kind != 7) live.push_back({(int)i, r.kind});
            else {
                live.push_back({push({ARM_FIELD, (Word)i, 0, ARM_OWNER}), ARM_OWNER});
                live.push_back({push({ARM_FIELD, (Word)i, 1, ARM_OWNER}), ARM_OWNER});
            }
        }
        build(4 + next(8));
    }
};

// Takes the compile flags and a number for the program.
static std::vector<Function> generate(char **argv) {
    unwind = atoi(argv[0]) & 2;
    unsigned number = (unsigned)atoi(argv[1]);
    seed = 0x9e3779b97f4a7c15u * (number + 1);
    for (int i = 0; i < 8; ++i) next(1);
    std::vector<Function> group(FUNCTIONS);
    for (Function &f : group) {
        const Role results[] = {Number, Owner, Try, Try};
        f.signature.result = results[next(4)];
        std::vector<Role> &params = f.signature.params;
        params = {Number, Number};
        if (f.signature.result.kind == ARM_TRY_OWNER && next(4)) params.push_back(Kept);
        for (unsigned n = next(3); n; --n) params.push_back(next(3) ? Owner : Borrow);
        if (params.size() < 5 && next(3) == 0) params.push_back(Owners);
    }
    for (int i = FUNCTIONS - 1; i >= 0; --i) Builder(group, i, group[i]).start();
    return group;
}

#ifdef PRODUCER
static const char *import_names[] = {
    "host_open", "host_read", "host_take", "host_copy", "host_release", "host_try_open", "host_try_swap",
    "host_try_join", "host_open_pair", "host_open_item", "host_take_pair",
    "host_view", "host_peek", "host_read_two", "host_read_take", "host_report",
};

struct Encoder {
    std::vector<Word> words;
    void put(std::initializer_list<Word> list) { words.insert(words.end(), list); }
    void role(Role r) {
        put({r.kind});
        if (r.kind == 7) put({r.first, r.second});
    }
    void signature(const Signature &s) {
        role(s.result);
        put({(Word)s.params.size()});
        for (Role r : s.params) role(r);
    }
    void edge(const Edge &e) {
        put({e.target, (Word)e.args.size()});
        words.insert(words.end(), e.args.begin(), e.args.end());
    }
    void block(const Block &b) {
        put({(Word)b.nodes.size()});
        for (const Node &n : b.nodes) {
            put({n.op});
            switch (n.op) {
            case ARM_CONST: put({ARM_I64, n.a}); break;
            case ARM_FIELD: case ARM_SUB: put({n.a, n.b}); break;
            case ARM_TO_BOOL: put({n.a}); break;
            case ARM_MAKE_PAIR: put({n.args[0], n.args[1]}); break;
            case ARM_CHECKED: put({n.a, n.args[0], n.args[1], n.b, FUNCTIONS + Report}); break;
            case ARM_INDIRECT: put({n.b}); [[fallthrough]];
            default:
                put({n.a, (Word)n.args.size()});
                words.insert(words.end(), n.args.begin(), n.args.end());
            }
        }
        put({b.exit});
        if (b.exit == ARM_RETURN || b.exit == ARM_BRANCH) put({b.value});
        if (b.exit == ARM_JUMP || b.exit == ARM_BRANCH || b.exit == ARM_CHECK_OWNER) edge(b.yes);
        if (b.exit == ARM_BRANCH || b.exit == ARM_CHECK_OWNER) edge(b.no);
    }
};

int main(int argc, char **argv) {
    assert(argc == 4);
    std::vector<Function> group = generate(argv + 2);
    Encoder out;
    Word features = ARM_FEATURE_SCALARS | ARM_FEATURE_FFI | ARM_FEATURE_HANDLES | ARM_FEATURE_TRY_OWNER |
                    ARM_FEATURE_FAILURE | ARM_FEATURE_PAIRS | ARM_FEATURE_PAIR_ARGS | ARM_FEATURE_MANAGED_PAIRS |
                    ARM_FEATURE_PAIR_TRANSFERS | ARM_FEATURE_PROJECTIONS | ARM_FEATURE_LOCAL_PROJECTIONS |
                    ARM_FEATURE_BORROW_PAIRS | ARM_FEATURE_BORROW_RESULTS;
    if (unwind) features |= ARM_FEATURE_CHECKED | ARM_FEATURE_BOUNDS | ARM_FEATURE_CLEANUP | ARM_FEATURE_GUARD_CLEANUP;
    out.put({0x41524d54, 1, 33, features, 0, FUNCTIONS, IMPORTS});
    if (unwind) out.put({FUNCTIONS + Release});
    std::string names;
    for (int i = 0; i < FUNCTIONS; ++i) names += "owner_f" + std::to_string(i) + ",";
    for (const char *name : import_names) names += std::string(name) + ",";
    names.pop_back();
    for (const Function &f : group) out.signature(f.signature);
    for (const Signature &s : imports) out.signature(s);
    for (const Function &f : group) {
        out.put({(Word)f.blocks.size()});
        for (size_t i = 0; i < f.blocks.size(); ++i) {
            if (i) {
                out.put({(Word)f.blocks[i].params.size()});
                for (Role r : f.blocks[i].params) out.role(r);
            }
            out.block(f.blocks[i]);
        }
    }
    coil_runtime *runtime = coil_runtime_new();
    assert(runtime);
    coil_handle h = armature_compile_typed_v1(argv[1], names.c_str(), out.words.data(), (Word)out.words.size(), atoi(argv[2]));
    assert(h);
    Word size = armature_size_v1(h);
    if (size <= 0) {
        const char *error = armature_error_v1(h);
        fprintf(stderr, "seed %s: %s\n", argv[3], error ? error : "compilation failed");
        return 1;
    }
    std::vector<char> bytes((size_t)size);
    assert(armature_copy_v1(h, bytes.data(), size) == size);
    assert(fwrite(bytes.data(), 1, bytes.size(), stdout) == bytes.size());
    coil_handle_release(h);
    coil_runtime_free(runtime);
}
#else

enum class Fault { Throw, Zero, Large };
struct Failure { Word reason, site; };
struct Pair { Word first, second; };

// The generated code and the interpreter each get a host in the same state.
// Rows are never reused, so a second release or a use after one is an error.
struct Host {
    Word at = 0, calls = 0;
    Fault fault = Fault::Throw;
    std::vector<unsigned char> live;
    std::string trace;

    bool hit(Fault f) const { return calls == at && fault == f; }
    void enter(const char *name) {
        ++calls;
        trace += name;
    }
    void leave() const {
        if (hit(Fault::Throw)) throw Failure{-1, calls};
    }
    Word add() {
        live.push_back(1);
        return INT64_MIN + (Word)live.size() * 0x100000003LL;
    }
    // A view has the handle of its owner plus one. It dies with the owner.
    static Word owner(Word row) { return row - ((std::uint64_t)row - (std::uint64_t)INT64_MIN) % 0x100000003ULL; }
    size_t lent(Word row) {
        Word source = owner(row);
        if (row - source == 1) trace += "v";
        return find(row - source > 1 ? row : source);
    }
    size_t find(Word row) {
        Word offset = (Word)((std::uint64_t)row - (std::uint64_t)INT64_MIN);
        size_t index = (size_t)(offset / 0x100000003LL) - 1;
        if (offset <= 0 || offset % 0x100000003LL || index >= live.size() || !live[index]) {
            fprintf(stderr, "invalid or dead handle %llx after%s\n", (unsigned long long)row, trace.c_str());
            abort();
        }
        trace += std::to_string(index);
        return index;
    }
    void drop(Word row) { live[find(row)] = 0; }

    Word open(Word) {
        enter(" o");
        leave();
        return add();
    }
    Word read(Word row, Word n) {
        enter(" r");
        lent(row);
        trace += "," + std::to_string(n);
        leave();
        return hit(Fault::Large) ? INT64_MAX : calls % 3;
    }
    Word take(Word row) {
        enter(" t");
        drop(row);
        leave();
        return hit(Fault::Large) ? INT64_MAX : calls % 2;
    }
    Word copy(Word row) {
        enter(" c");
        lent(row);
        leave();
        return add();
    }
    void release(Word row) {
        trace += " -";
        drop(row);
    }
    Word try_open(Word) {
        enter(" O");
        leave();
        return hit(Fault::Zero) ? 0 : add();
    }
    Word try_swap(Word row, Word) {
        enter(" S");
        size_t index = find(row);
        leave();
        if (hit(Fault::Zero)) return 0;
        // A successful update may keep the address.
        if (calls % 2) return row;
        live[index] = 0;
        return add();
    }
    Word try_join(Word row, Word moved, Word borrowed) {
        enter(" J");
        size_t index = find(row);
        trace += ",";
        lent(borrowed);
        trace += ",";
        drop(moved);
        leave();
        if (hit(Fault::Zero)) return 0;
        live[index] = 0;
        return add();
    }
    Pair open_pair(Word) {
        enter(" P");
        leave();
        Word first = add();
        return {first, add()};
    }
    Pair open_item(Word) {
        enter(" I");
        leave();
        return {hit(Fault::Large) ? INT64_MAX : calls % 4, add()};
    }
    Word take_pair(Pair p) {
        enter(" T");
        drop(p.first);
        trace += ",";
        drop(p.second);
        leave();
        return calls % 5;
    }
    Word view(Word row) {
        enter(" w");
        lent(row);
        leave();
        return owner(row) + 1;
    }
    Pair peek(Word row) {
        enter(" p");
        lent(row);
        leave();
        return {owner(row) + 1, add()};
    }
    Word read_two(Pair p) {
        enter(" R");
        lent(p.first);
        trace += ",";
        lent(p.second);
        leave();
        return hit(Fault::Large) ? INT64_MAX : calls % 4;
    }
    Word read_take(Pair p) {
        enter(" M");
        lent(p.first);
        trace += ",";
        drop(p.second);
        leave();
        return calls % 3;
    }
    Word report(Word reason, Word site) {
        trace += " !" + std::to_string(reason) + "@" + std::to_string(site);
        throw Failure{reason, site};
    }
};
static Host real;

extern "C" {
Word host_open(Word n) { return real.open(n); }
Word host_read(Word row, Word n) { return real.read(row, n); }
Word host_take(Word row) { return real.take(row); }
Word host_copy(Word row) { return real.copy(row); }
void host_release(Word row) noexcept { real.release(row); }
Word host_try_open(Word n) { return real.try_open(n); }
Word host_try_swap(Word row, Word n) { return real.try_swap(row, n); }
Word host_try_join(Word row, Word moved, Word lent) { return real.try_join(row, moved, lent); }
Pair host_open_pair(Word n) { return real.open_pair(n); }
Pair host_open_item(Word n) { return real.open_item(n); }
Word host_take_pair(Pair p) { return real.take_pair(p); }
Word host_view(Word row) { return real.view(row); }
Pair host_peek(Word row) { return real.peek(row); }
Word host_read_two(Pair p) { return real.read_two(p); }
Word host_read_take(Pair p) { return real.read_take(p); }
Word host_report(Word reason, Word site) { return real.report(reason, site); }
}

// Follows the ownership rules in docs/handoff.md, one block at a time.
struct Interpreter {
    struct Value { int kind; Word first, second; };
    const std::vector<Function> &group;
    Host host{};

    Pair invoke(int symbol, const std::vector<Value> &args) {
        if (symbol < FUNCTIONS) {
            std::vector<Word> words;
            for (const Value &v : args) {
                words.push_back(v.first);
                if (v.kind == 7) words.push_back(v.second);
            }
            return {run(symbol, words), 0};
        }
        Word a = args[0].first, b = args.size() > 1 ? args[1].first : 0;
        switch (symbol - FUNCTIONS) {
        case Open: return {host.open(a), 0};
        case Read: return {host.read(a, b), 0};
        case Take: return {host.take(a), 0};
        case Copy: return {host.copy(a), 0};
        case Release: host.release(a); return {0, 0};
        case TryOpen: return {host.try_open(a), 0};
        case TrySwap: return {host.try_swap(a, b), 0};
        case TryJoin: return {host.try_join(a, b, args[2].first), 0};
        case OpenPair: return host.open_pair(a);
        case OpenItem: return host.open_item(a);
        case TakePair: return {host.take_pair({a, args[0].second}), 0};
        case View: return {host.view(a), 0};
        case Peek: return host.peek(a);
        case ReadTwo: return {host.read_two({a, args[0].second}), 0};
        case ReadTake: return {host.read_take({a, args[0].second}), 0};
        default: abort();
        }
    }

    Word run(int index, const std::vector<Word> &words) {
        const Function &f = group[index];
        std::vector<Value> v;
        for (size_t i = 0, k = 0; i < f.signature.params.size(); ++i) {
            int kind = f.signature.params[i].kind;
            v.push_back({kind, words[k], kind == 7 ? words[k + 1] : 0});
            k += kind == 7 ? 2 : 1;
        }
        // Consumed handles get kind I64, so only live owners remain.
        auto cleanup = [&] {
            for (size_t i = v.size(); i--;)
                if (v[i].kind == ARM_OWNER) host.release(v[i].first);
        };
        for (int at = 0;;) {
            const Block &b = f.blocks[at];
            for (const Node &n : b.nodes) {
                Value out{ARM_I64, 0, 0};
                switch (n.op) {
                case ARM_CONST: out.first = n.a; break;
                case ARM_SUB: out.first = v[n.a].first - v[n.b].first; break;
                case ARM_TO_BOOL: out.first = v[n.a].first != 0; break;
                case ARM_FIELD:
                    out = {(int)n.c, n.b ? v[n.a].second : v[n.a].first, 0};
                    break;
                case ARM_MAKE_PAIR:
                    out = {7, v[n.args[0]].first, v[n.args[1]].first};
                    for (int k = 0; k < 2; ++k)
                        if (n.a >> k & 1) v[n.args[k]].kind = ARM_I64;
                    break;
                case ARM_CHECKED: {
                    Word x = v[n.args[0]].first, y = v[n.args[1]].first;
                    bool bounds = n.a == ARM_BOUNDS;
                    bool bad = bounds ? (std::uint64_t)x >= (std::uint64_t)y : __builtin_add_overflow(x, y, &out.first);
                    if (bad) {
                        cleanup();
                        host.report(bounds ? 5 : 1, n.b);
                    }
                    if (bounds) out.first = x;
                    break;
                }
                default: {
                    const Signature &s = n.a < FUNCTIONS ? group[n.a].signature : imports[n.a - FUNCTIONS];
                    std::vector<Value> args;
                    for (size_t i = 0; i < n.args.size(); ++i) {
                        Value &value = v[n.args[i]];
                        args.push_back({s.params[i].kind, value.first, value.second});
                        if (s.params[i].kind == ARM_OWNER || s.params[i].kind == 7) value.kind = ARM_I64;
                    }
                    Pair result;
                    try {
                        result = invoke((int)n.a, args);
                    } catch (const Failure &) {
                        cleanup();
                        throw;
                    }
                    out = {s.result.kind, result.first, result.second};
                    if (out.kind == ARM_TRY_OWNER) out.kind = ARM_OWNER;
                }
                }
                v.push_back(out);
            }
            if (b.exit == ARM_RETURN) return v[b.value].first;
            if (b.exit == ARM_RETURN_FAILURE) return 0;
            const Edge &e = b.exit == ARM_CHECK_OWNER ? (v.back().first ? b.yes : b.no)
                          : b.exit == ARM_BRANCH ? (v[b.value].first ? b.yes : b.no) : b.yes;
            std::vector<Value> args;
            for (size_t i = 0; i < e.args.size(); ++i)
                args.push_back({f.blocks[e.target].params[i].kind, v[e.args[i]].first, 0});
            v = std::move(args);
            at = e.target;
        }
    }
};

extern "C" {
#define DECLARE(n) Word owner_f##n(Word, Word, Word, Word, Word, Word);
#define TEN(M, t) M(t##0) M(t##1) M(t##2) M(t##3) M(t##4) M(t##5) M(t##6) M(t##7) M(t##8) M(t##9)
#define ALL(M) TEN(M, ) TEN(M, 1) TEN(M, 2) TEN(M, 3) M(40) M(41) M(42) M(43) M(44) M(45) M(46) M(47)
ALL(DECLARE)
}
#define ENTRY(n) owner_f##n,
static Word (*const entries[FUNCTIONS])(Word, Word, Word, Word, Word, Word) = {ALL(ENTRY)};

struct Outcome { bool threw; Word first, second; };
template <typename Call> static Outcome observe(Call call) {
    try {
        return {false, call(), 0};
    } catch (const Failure &e) {
        return {true, e.reason, e.site};
    }
}

int main(int argc, char **argv) {
    assert(argc == 3);
    const char *number = argv[2];
    std::vector<Function> group = generate(argv + 1);
    unsigned runs = 0, throws = 0, zeros = 0;
    Word calls = 0, failed = 0, longest = 0;
    for (int index = 0; index < FUNCTIONS; ++index) {
        const Function &f = group[index];
        for (Fault fault : {Fault::Zero, Fault::Large, Fault::Throw}) {
            if (fault == Fault::Throw && !unwind) break;
            // at = 0 fails nothing and counts the calls. Fail each of them.
            Word total = 0;
            for (Word at = 0; at <= total; ++at) {
                Host start;
                start.at = at, start.fault = fault;
                std::vector<Word> words = {3, (Word)(std::intptr_t)host_take};
                // What the caller still owns when the call returns or throws.
                std::vector<unsigned char> expected;
                std::vector<int> conditional;
                for (size_t i = 2; i < f.signature.params.size(); ++i) {
                    int kind = f.signature.params[i].kind;
                    for (int k = kind == 7 ? 2 : 1; k; --k) {
                        if (kind == ARM_ON_SUCCESS) conditional.push_back((int)expected.size());
                        expected.push_back(kind == ARM_BORROW);
                        words.push_back(start.add());
                    }
                }
                Interpreter model{group, start};
                Outcome want = observe([&] { return model.run(index, words); });
                real = start;
#ifdef _WIN32
                // Windows passes a pair as the address of a copy.
                std::vector<Word> pairs = words;
                words.clear();
                for (size_t i = 0, k = 0; i < f.signature.params.size(); ++i) {
                    bool pair = f.signature.params[i].kind == 7;
                    words.push_back(pair ? (Word)(std::intptr_t)&pairs[k] : pairs[k]);
                    k += pair ? 2 : 1;
                }
#endif
                words.resize(6);
                Outcome got = observe([&] {
                    return entries[index](words[0], words[1], words[2], words[3], words[4], words[5]);
                });
                bool same = got.threw == want.threw && got.first == want.first && got.second == want.second;
                if (!same || real.trace != model.host.trace || real.live != model.host.live) {
                    fprintf(stderr, "seed %s function %d fault %d at %lld\nexpected%s\n     got%s\n", number, index,
                            (int)fault, (long long)at, model.host.trace.c_str(), real.trace.c_str());
                    return 1;
                }
                // Count rows without the interpreter: a throw or a zero result
                // leaves conditional inputs, a result is one new obligation.
                expected.resize(real.live.size());
                int kind = f.signature.result.kind;
                if (got.threw || (kind == ARM_TRY_OWNER && !got.first))
                    for (int i : conditional) expected[i] = 1;
                if (!got.threw && kind != ARM_I64 && got.first) expected[real.find(got.first)] = 1;
                if (real.live != expected) {
                    fprintf(stderr, "seed %s function %d fault %d at %lld leaks or loses an owner:%s\n", number, index,
                            (int)fault, (long long)at, real.trace.c_str());
                    return 1;
                }
                ++runs;
                throws += got.threw;
                zeros += !got.threw && kind == ARM_TRY_OWNER && !got.first;
                if (!at) {
                    total = real.calls;
                    if (fault == Fault::Zero) calls += total, longest = std::max(longest, total);
                }
                if (fault == Fault::Throw && at) {
                    // Nothing catches an exception, so call at was the last one.
                    assert(got.threw && got.second == at);
                    ++failed;
                }
            }
        }
    }
    assert(!throws == !unwind && zeros);
    assert(failed == (unwind ? calls : 0));
    // This group has a function with more than 100 calls. Its last ones have
    // other live owners than the first 100.
    if (unwind && !strcmp(number, "1")) assert(longest > 100);
    printf("seed %s: %u runs, %u exceptions and %u zero results match\n", number, runs, throws, zeros);
}
#endif
