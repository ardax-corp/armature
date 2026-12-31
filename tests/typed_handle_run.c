// Fixed arena with no address reuse during a trial. A moved or released
// handle stays poisoned, even when the new payload has identical bits.
typedef struct {
    unsigned refs, length, values[32];
} Vector;
static Vector arena[36];
static unsigned used, retains, releases, copies, checks, pushes, reads, errors;

extern Vector *typed_apply(Vector *, Vector *(*)(Vector *));
extern Vector *typed_push(Vector *, unsigned);
extern unsigned typed_attempt(Vector *, unsigned, _Bool);

static Vector *allocate(void) {
    Vector *v = &arena[used++];
    v->refs = 1;
    v->length = 0;
    return v;
}

static Vector *duplicate(Vector *v) {
    Vector *out = allocate();
    if (!v->refs) ++errors;
    out->length = v->length;
    for (unsigned i = 0; i < v->length; ++i) out->values[i] = v->values[i];
    return out;
}

_Bool host_unique(Vector *v) {
    ++checks;
    if (!v->refs) ++errors;
    return v->refs == 1;
}

Vector *host_copy(Vector *v) {
    ++copies;
    if (v->refs < 2) ++errors;
    return duplicate(v);
}

Vector *host_retain(Vector *v) {
    ++retains;
    if (!v->refs) ++errors;
    ++v->refs;
    return v;
}

void host_release(Vector *v) {
    ++releases;
    if (!v->refs) ++errors;
    else --v->refs;
}

Vector *host_push(Vector *v, unsigned x) {
    ++pushes;
    if (v->refs != 1) ++errors;
    Vector *out = duplicate(v);
    v->refs = 0;
    out->values[out->length++] = x;
    return out;
}

unsigned host_sum(Vector *v) {
    ++reads;
    if (!v->refs) ++errors;
    unsigned sum = 0;
    for (unsigned i = 0; i < v->length; ++i) sum += v->values[i];
    return sum;
}

int main(void) {
    for (unsigned n = 0; n < 32; ++n) {
        for (unsigned fail = 0; fail < 2; ++fail) {
            used = retains = releases = copies = checks = pushes = reads = 0;
            Vector *v = allocate();
            v->values[v->length++] = 37;
            unsigned result = typed_attempt(v, n, fail);
            if (result != (fail ? ~0u : 37 + n * (n + 1) / 2)) return 1;
            if (v->refs != 1 || v->length != 1 || v->values[0] != 37) return 2;
            if (retains != 1 || releases != 1 + !!n || copies != !!n) return 3;
            if (checks != n || pushes != n || reads != !fail || used != 1 + !!n + n) return 4;
            for (unsigned i = 1; i < used; ++i)
                if (arena[i].refs) return 5;
            // Transfer the sole remaining owner. No copy-on-write clone.
            Vector *next = typed_push(v, n);
            if (next == v || v->refs || next->refs != 1 || copies != !!n) return 6;
            if (next->length != 2 || next->values[0] != 37 || next->values[1] != n) return 7;
            // The retained owner has the same bits but an independent lifetime.
            if (typed_apply(next, host_retain) != next || next->refs != 1) return 9;
            if (retains != 2 || releases != 2 + !!n) return 10;
            host_release(next);
            if (errors) return 8;
        }
    }
    return 0;
}
