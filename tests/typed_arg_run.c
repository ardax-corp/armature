// Fixed C layout with mixed fields, register exhaustion and stack arguments.
typedef unsigned long long Word;
typedef struct { Word first, second; } Words;
typedef struct { double first, second; } Doubles;
typedef struct { Word tag; double weight; } Item;
typedef struct { double weight; Word tag; } Reversed;
typedef Item (*Combine)(Item, Reversed);
extern Item typed_mix(Item, Reversed);
extern Item typed_map(Combine, Item, Reversed);
extern Word typed_five(Word, Word, Word, Word, Word, Words, Word);
extern Word typed_seven(Word, Word, Word, Word, Word, Word, Word, Words, Word);
extern double typed_fp(double, double, double, double, double, double, double, Doubles, double);
extern Item typed_repeat(unsigned, Item);

Item host_mix(Item a, Reversed b) {
    return (Item){a.tag ^ b.tag, a.weight + 3 * b.weight};
}

static Item combine(Item a, Reversed b) {
    return (Item){a.tag - 7 * b.tag, a.weight * 2 - b.weight};
}

Word host_five(Word a, Word b, Word c, Word d, Word e, Words pair, Word z) {
    return a + 2*b + 3*c + 4*d + 5*e + 6*pair.first + 7*pair.second + 8*z;
}

Word host_seven(Word a, Word b, Word c, Word d, Word e, Word f, Word g, Words pair, Word z) {
    return host_five(a,b,c,d,e,pair,z) + 9*f + 10*g;
}

double host_fp(double a, double b, double c, double d, double e, double f, double g,
               Doubles pair, double z) {
    return a + 2*b + 3*c + 4*d + 5*e + 6*f + 7*g + 8*pair.first + 9*pair.second + 10*z;
}

int main(void) {
    for (unsigned i = 0; i < 64; ++i) {
        Word x = i * 0x8100000000000031ULL;
        double y = i * 0.125;
        Item a = {x, y};
        Reversed b = {2-y, ~x + 17};
        Item m = typed_mix(a,b);
        if (m.tag != x + b.tag || m.weight != y - b.weight) return 1;
        Item n = typed_map(combine,a,b);
        Item ref = combine(host_mix(a,b),b);
        if (n.tag != ref.tag + b.tag || n.weight != ref.weight - b.weight) return 2;
        Words p = {x+41, x^7};
        if (typed_five(x,2,3,4,5,p,99) != host_five(99,2,3,4,5,p,x)) return 3;
        if (typed_seven(x,2,3,4,5,6,7,p,99) != host_seven(99,2,3,4,5,6,7,p,x)) return 4;
        Doubles d = {3*y, y-2};
        if (typed_fp(y,2,3,4,5,6,7,d,99) != host_fp(99,2,3,4,5,6,7,d,y)) return 5;
        Item r = typed_repeat(i,a);
        if (r.tag != x + 3*i || r.weight != y) return 6;
    }
    return 0;
}
