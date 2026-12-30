// The public ABI is a platform C struct, including for mixed pairs.
typedef long long integer;
typedef struct { integer first, second; } II;
typedef struct { double first, second; } FF;
typedef struct { integer first; double second; } IF;
typedef struct { double first; integer second; } FI;
extern II choice(integer, _Bool);
extern FI reading(double, _Bool);
extern II integers(integer, integer);
extern integer distance(integer, integer);
extern FF doubles(double, double);
extern double difference(double, double);
extern IF values(integer, double);
extern double combine_pair(integer, double);
extern FI reversed(integer, double);

int main(void) {
    const integer wide = 0x123456789abcdefLL;
    II some = choice(wide, 1), none = choice(-19, 0);
    if (some.first != wide || some.second != 1 || none.first || none.second) return 1;
    FI zero = reading(-0.0, 1), empty = reading(-1.25, 0);
    union { double d; unsigned long long bits; } bits = {zero.first};
    if (bits.bits != 1ULL << 63 || zero.second != 1 || empty.first || empty.second) return 2;
    II pair = integers(-9, wide);
    if (pair.first != -9 || pair.second != wide || distance(wide, -9) != (wide ^ -9LL)) return 3;
    FF both = doubles(3.125, -7.5);
    if (both.first != -7.5 || both.second != 3.125 || difference(3.125, -7.5) != -10.625) return 4;
    IF mixed = values(wide, -4.25);
    if (mixed.first != wide || mixed.second != -4.25 || combine_pair(-17, 0.125) != -16.875) return 5;
    FI swapped = reversed(wide, -4.25);
    if (swapped.first != -4.25 || swapped.second != wide) return 6;
    return 0;
}
