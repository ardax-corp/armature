// The compiler supplies the flattened $words entries. A C caller uses
// the declared struct result, including ARM64 homogeneous aggregates.
typedef long long I;
#ifdef LIMIT
// The format-boundary section extends triple with repeated v0 words.
typedef struct { I left; double scale; I tail[14]; } Limit;
extern Limit triple$words(I, double, I);
int main(void) {
    Limit r = triple$words(39, 3.125, -13);
    if (r.left != -13 || r.scale != 3.125) return 1;
    for (int i = 0; i < 14; ++i)
        if (r.tail[i] != 39) return 2;
    return 0;
}
#else
typedef struct { I left; double scale; I right; } Mixed;
typedef struct { double a, b, c; } Three;
typedef struct { double a, b, c, d; } Four;
typedef struct { I active, key; double value; I empty, last; } Packet;
extern Mixed triple$words(I, double, I);
extern Three three_doubles$words(double, double, double);
extern Four four_doubles$words(double, double);
extern Packet packet$words(I, double, _Bool);
extern I word_mix(I, I);
extern double shifted(double, double, double);
extern double diagonal(double, double);
extern double amount_if(I, double, _Bool);

int main(void) {
    I big = 0x123456789abcdefLL;
    Mixed m = triple$words(big, -0.0, -13);
    union { double d; unsigned long long bits; } zero = {m.scale};
    if (m.left != -13 || zero.bits != (1ULL << 63) || m.right != big) return 1;
    if (word_mix(big, -71) != (big ^ -71LL)) return 2;
    Three a = three_doubles$words(-1.5, 2.25, 4.0);
    if (a.a != 4.0 || a.b != -1.5 || a.c != 2.25) return 3;
    if (shifted(-1.5, 2.25, 4.0) != 7.75) return 4;
    Four b = four_doubles$words(6.5, 2.0);
    if (b.a != 6.5 || b.b != 2.0 || b.c != 8.5 || b.d != 4.5) return 5;
    if (diagonal(6.5, 2.0) != 38.25) return 6;
    Packet p = packet$words(big, -3.25, 1);
    if (p.active != 1 || p.key != big || p.value != -3.25 || p.empty || p.last != 37) return 7;
    p = packet$words(big, -3.25, 0);
    if (p.active || p.key || p.value != 3.25 || p.empty != 1 || p.last != big) return 8;
    if (amount_if(big, -3.25, 1) != -3.25 || amount_if(big, -3.25, 0) != 4.25) return 9;
    return 0;
}
#endif
