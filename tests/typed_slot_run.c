// A private loop state, a pair with exact F32 bits and two C-visible slots.
typedef unsigned long long Word;
typedef struct { unsigned tag; float value; } Tagged;
typedef struct { Tagged item; Word key; } Record;
typedef union { float value; unsigned bits; } Bits;
_Static_assert(sizeof(Record) == 16, "record layout");
extern float typed_slot_loop(unsigned, float, float);
extern float typed_value_loop(unsigned, float, float);
extern Tagged typed_slot_touch(unsigned, float, Word);
extern Tagged typed_slot_pair(unsigned, float);

static unsigned edits;
void host_edit(Record *record, Word *key) {
    Word a = (Word)record, b = (Word)key;
    if ((a & 15) || (b & 7) || (a < b + 8 && b < a + 16) || record->key != *key)
        return;
    ++edits;
    record->item.tag += 3;
    record->item.value += 0.25f;
    *key ^= 0x5a5a1234u;
}

int main(void) {
    for (unsigned i = 0; i < 64; ++i) {
        float start = (i & 1) ? 16777216.0f : -2.0f;
        float delta = (i & 1) ? 1.0f : 0.125f;
        float expected = start;
        for (unsigned j = 0; j < i; ++j) expected += delta;
        if (typed_slot_loop(i, start, delta) != expected ||
            typed_value_loop(i, start, delta) != expected) return 1;
        Word key = 0x8555000100000021ULL * (i + 1);
        Tagged t = typed_slot_touch(i, i * 0.5f, key);
        if (edits != i + 1 || t.tag != ((i + 3) ^ (unsigned)key ^ 0x5a5a1234u) ||
            t.value != i * 0.5f + 0.25f) return 2;
        unsigned bits = (i & 1) ? 0x80000000u : 0x7fc12345u + i;
        Tagged p = typed_slot_pair(~i, (Bits){.bits = bits}.value);
        if (p.tag != ~i || (Bits){.value = p.value}.bits != bits) return 3;
    }
    return 0;
}
