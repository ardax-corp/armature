// Run from the freestanding Darwin arm64 entry point.
typedef unsigned long long word;
typedef unsigned __int128 wide;
#define WORDS word a,word b,word c,word d,word e,word f,word g,word h
#define MIXED WORDS, _Bool i, _Bool j, int k, int l, float m, float n, float o, float p, \
    float q, float r, float s, float t, float u, float v, double x, _Bool y, word z
#define WIDE word a,wide b,word c,word d,word e,word f,word g,int h,int i,wide j,word k
extern word relay_mixed(MIXED);
extern wide relay_wide(WIDE);
extern wide last_pair(word,word,word,word,word,word,word,wide,word);
extern _Bool large_frame(WORDS, word,word,word,_Bool);

word check_mixed(MIXED) {
    return a==8 && b==2 && c==3 && d==4 && e==5 && f==6 && g==7 && h==1 &&
           i && !j && k==-18 && l==523 && m==1 && n==2 && o==3 && p==4 &&
           q==5 && r==6 && s==7 && t==8 && u==1.25f && v==-2.5f &&
           x==23.125 && y && z==0x123456789abcdef0ULL;
}

wide check_wide(WIDE) {
    if (a!=7 || c!=3 || d!=4 || e!=5 || f!=6 || g!=1 || h!=-42 || i!=99 || k!=82)
        return 0;
    return b - j;
}


struct point { float xy[2], z; };
struct point make_point(float value) {
    return (struct point){{value, -1.5f}, 3.25f};
}
extern struct point reverse_point(float);
struct pair { float x, y; };
struct doubles { double x, y, z; };
#define D5 double j, double k, double l, double m, double n
#define D7 D5, double o, double p
#define POINTS int tag, struct point xyz, float tail, struct pair pair, struct doubles triple, int end
#define CASE(N, EXTRA) \
    extern word relay_points##N(WORDS, D##N, POINTS); \
    word check_points##N(WORDS, D##N, POINTS) { \
        union { float f; unsigned u; } zero = {xyz.xy[0]}, nan = {xyz.xy[1]}; \
        return a==1 && b==2 && c==3 && d==4 && e==5 && f==6 && g==7 && h==8 && \
               j==1 && k==2 && l==3 && m==4 && n==5 && (EXTRA) && tag==-42 && \
               zero.u==0x80000000u && nan.u==0x7fc01234u && xyz.z==7.25f && \
               tail==-2.5f && pair.x==8 && pair.y==3 && triple.x==10.5 && \
               triple.y==2 && triple.z==1 && end==513; \
    }
CASE(5, 1)
CASE(7, o==6 && p==7)
struct packet { word a, b, c; };
struct words { word low, high; };
#define PACKET word a, word b, word c, word d, word e, word f, word g, \
               struct words pair, struct packet packet, word tail
extern struct packet relay_packet(PACKET);
struct packet check_packet(PACKET) {
    struct packet result = {0, pair.low + packet.b, pair.high + packet.c};
    volatile word *ptr = &packet.a;
    if (a!=1 || b!=2 || c!=3 || d!=4 || e!=5 || f!=6 || g!=7 || *ptr!=17 || tail!=99)
        result.b ^= 1;
    *ptr = 0;
    return result;
}

static _Bool check_records(word a, word b) {
    union { unsigned u; float f; } nan = {0x7fc01234u};
    struct point xyz = {{7.25f, nan.f}, -0.0f};
    struct pair pair = {3, 8};
    struct doubles triple = {1, 2, 10.5};
    struct packet packet = {17, 23, 27};
    struct words words = {a,b};
    struct point reversed = reverse_point(7.5f);
    if (reversed.xy[0]!=3.25f || reversed.xy[1]!=-1.5f || reversed.z!=7.5f) return 0;
    struct packet out = relay_packet(1,2,3,4,5,6,7,words,packet,99);
    return out.a==17 && out.b==b+23 && out.c==a+27 &&
        relay_points5(1,2,3,4,5,6,7,8,1,2,3,4,5,-42,xyz,-2.5f,pair,triple,513) &&
        relay_points7(1,2,3,4,5,6,7,8,1,2,3,4,5,6,7,-42,xyz,-2.5f,pair,triple,513);
}

_Bool check_darwin(word a, word b) {
    wide one = ((wide)a << 64) | b;
    wide two = ((wide)(b ^ 77) << 64) | (a + 42);
    return check_records(a,b) && relay_mixed(1,2,3,4,5,6,7,8,0,1,523,-18,1,2,3,4,5,6,7,8,-2.5f,1.25f,
                       23.125,1,0x123456789abcdef0ULL) &&
           relay_wide(1,one,3,4,5,6,7,99,-42,two,82) == two - one &&
           last_pair(b,2,3,4,5,6,7,two,a) == (one ^ two) &&
           large_frame(1,2,3,4,5,6,7,8,9,10,11,a&1) == (a&1);
}
