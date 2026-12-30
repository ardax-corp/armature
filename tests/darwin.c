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

_Bool check_darwin(word a, word b) {
    wide one = ((wide)a << 64) | b;
    wide two = ((wide)(b ^ 77) << 64) | (a + 42);
    return relay_mixed(1,2,3,4,5,6,7,8,0,1,523,-18,1,2,3,4,5,6,7,8,-2.5f,1.25f,
                       23.125,1,0x123456789abcdef0ULL) &&
           relay_wide(1,one,3,4,5,6,7,99,-42,two,82) == two - one &&
           last_pair(b,2,3,4,5,6,7,two,a) == (one ^ two) &&
           large_frame(1,2,3,4,5,6,7,8,9,10,11,a&1) == (a&1);
}
