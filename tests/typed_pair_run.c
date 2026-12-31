// The same declarations exercise register and hidden-buffer returns.
typedef unsigned long long Word;
typedef struct { Word first, second; } Words;
typedef struct { double first, second; } Doubles;
typedef struct { Word tag; double weight; } Item;
typedef struct { double weight; Word tag; } Reversed;
typedef Item (*Factory)(Word, double);

extern Words typed_words(Word, Word);
extern Doubles typed_doubles(double, double);
extern Item typed_item(Word, double);
extern Reversed typed_flip(Word, double);
extern Item typed_join(_Bool, Word, double);
extern Item typed_live(Factory, Word, double);
extern Doubles typed_route(_Bool, Doubles (*)(double, double), double, double);
extern Words typed_forward_words(Word, Word);
extern Item typed_keep(Factory, Word, double);

static Doubles identity(double x, double y) {
    return (Doubles){x, y};
}

Item host_item(Word tag, double weight) {
    return (Item){tag + 11, weight * 3};
}

static Item adjust(Word tag, double weight) {
    return (Item){tag ^ 17, weight - 2};
}

int main(void) {
    for (int i = -64; i <= 64; ++i) {
        Word x = (Word)i * 0x8100000000000031ULL;
        double y = i * 0.125;
        Words w = typed_words(x, ~x);
        if (w.first != ~x || w.second != x) return 1;
        w = typed_forward_words(x, ~x);
        if (w.first != ~x || w.second != x) return 9;
        Doubles d = typed_doubles(y, 4 - y);
        if (d.first != 4 - y || d.second != y) return 2;
        d = typed_route(0, identity, y, 4 - y);
        if (d.first != 4 - y || d.second != y) return 10;
        d = typed_route(1, identity, y, 4 - y);
        if (d.first != y || d.second != 4 - y) return 11;
        Item a = typed_item(x, y);
        if (a.tag != x || a.weight != y) return 3;
        Item b = host_item(x, y);
        Item kept = typed_keep(adjust, x, y);
        if (kept.tag != b.tag || kept.weight != b.weight) return 12;
        Reversed r = typed_flip(x, y);
        if (r.tag != b.tag || r.weight != b.weight) return 4;
        Item c = typed_join(1, x, y);
        if (c.tag != a.tag || c.weight != a.weight) return 5;
        Item e = typed_join(0, x, y);
        if (e.tag != b.tag || e.weight != b.weight) return 6;
        Item f = typed_live(adjust, x, y);
        Item g = adjust(x, y);
        if (f.tag != b.tag + g.tag || f.weight != b.weight - g.weight) return 7;
    }
    union { Word bits; double value; } nan = {0x7ff8123456789abcULL};
    Doubles exact = typed_doubles(-0.0, nan.value);
    union { double value; Word bits; } payload = {exact.first}, sign = {exact.second};
    if (payload.bits != nan.bits || sign.bits != (1ULL << 63)) return 8;
    return 0;
}
