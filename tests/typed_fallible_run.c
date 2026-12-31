// Fixed arena with no reuse during a trial. Check the precise owner
// returned, consumed or released, including failures late in the loop.
typedef struct { unsigned live, sum; } Object;
typedef Object *(*Merge)(Object *, Object *, Object *);
extern unsigned typed_build(Object *, unsigned);
extern Object *typed_merge(Object *, Object *, Object *, Merge);

static Object pool[34];
static unsigned used, fail_at, attempts, drops, reads, errors;
static Object *last_drop;

static Object *make(unsigned sum) {
    Object *v = &pool[used++];
    v->live = 1;
    v->sum = sum;
    return v;
}

typedef struct { unsigned long long current, next; } Step;
Object *host_append(Object *v, Step step) {
    if (step.current != step.next + 1 || step.current > 32) ++errors;
    if (!v->live || v != &pool[used - 1]) ++errors;
    if (++attempts == fail_at) return 0;
    v->live = 0;
    return make(v->sum + (unsigned)step.current);
}

void host_drop(Object *v) {
    if (!v || !v->live) {
        ++errors;
        return;
    }
    v->live = 0;
    last_drop = v;
    ++drops;
}

unsigned host_read(Object *v) {
    if (!v->live) ++errors;
    ++reads;
    return v->sum;
}

static Object *merge(Object *a, Object *b, Object *c) {
    if (a != pool || b != pool + 1 || c != pool + 2) ++errors;
    host_drop(c);
    if (fail_at) return 0;
    host_drop(b);
    host_drop(a);
    return make(a->sum + b->sum);
}

int main(void) {
    for (unsigned n = 0; n <= 32; ++n) {
        for (fail_at = 0; fail_at <= n; ++fail_at) {
            used = attempts = drops = reads = 0;
            unsigned result = typed_build(make(11), n);
            if (result != (fail_at ? ~0u : 11 + n * (n + 1) / 2)) return 1;
            if (attempts != (fail_at ? fail_at : n) || reads != !fail_at) return 2;
            if (used != (fail_at ? fail_at : n + 1)) return 3;
            if (drops != 1 || last_drop != &pool[used - 1]) return 4;
            for (unsigned i = 0; i < used; ++i)
                if (pool[i].live) return 5;
        }
    }
    for (fail_at = 0; fail_at < 2; ++fail_at) {
        used = drops = 0;
        Object *a = make(17);
        Object *b = make(23);
        Object *c = make(31);
        Object *out = typed_merge(a, b, c, merge);
        if (out != (fail_at ? a : &pool[3]) || !out->live) return 6;
        if (out->sum != (fail_at ? 17u : 40u) || drops != (fail_at ? 2u : 3u)) return 7;
        host_drop(out);
        for (unsigned i = 0; i < used; ++i)
            if (pool[i].live) return 8;
    }
    return errors ? 9 : 0;
}
