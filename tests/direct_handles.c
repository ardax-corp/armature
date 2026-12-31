#include <stdint.h>

// Deliberately use opaque tokens, including a non-pointer high bit.
typedef uint64_t Handle;
#define A UINT64_C(0x8000000000000001)
#define B UINT64_C(0x123456789abcdef0)
extern Handle pick_handle(_Bool, Handle, Handle);
extern Handle relay_handle(_Bool, Handle, Handle);
extern Handle pick_items(_Bool, Handle, Handle);
#ifdef __APPLE__
extern Handle take_items(_Bool, Handle, Handle) __asm__("_pick_items$own");
#else
extern Handle take_items(_Bool, Handle, Handle) __asm__("pick_items$own");
#endif
extern int64_t combined_length(_Bool, _Bool, Handle, Handle);
extern int64_t handle_length(Handle);
extern _Bool handle_fits(Handle, int64_t);

static int refs[2], retains, releases, lengths, error;

static int index_of(Handle h) {
    if ((h != A && h != B) || refs[h == B] <= 0) error = 1;
    return h == B;
}

Handle test_retain(Handle h) {
    ++refs[index_of(h)];
    ++retains;
    return h;
}

void test_release(Handle h) {
    --refs[index_of(h)];
    ++releases;
}

int64_t test_length(Handle h) {
    ++lengths;
    return index_of(h) ? 7 : INT64_C(0x100000001);
}

int main(void) {
    refs[0] = refs[1] = 1;
    for (int alias = 0; alias <= 1; ++alias) {
        Handle b = alias ? A : B;
        for (int first = 0; first <= 1; ++first) {
            Handle expected = first ? A : b;
            for (int second = 0; second <= 1; ++second) {
                int64_t x = expected == A ? INT64_C(0x100000001) : 7;
                int64_t y = second && b == B ? 7 : second ? INT64_C(0x100000001) : x;
                int before = lengths;
                retains = releases = 0;
                if (combined_length(first, second, A, b) != x + y) return 8;
                if (lengths != before + 2 || retains || releases || error) return 9;
            }
            Handle x = relay_handle(first, A, b);
            Handle y = pick_items(first, A, b);
            if (x != expected || y != expected || retains != 2 || releases) return 1;
            if (refs[expected == B] != 3 || refs[expected != B] != 1) return 2;
            test_release(x);
            test_release(y);
            // The caller supplies one owner per position, including aliases.
            ++refs[0];
            ++refs[b == B];
            Handle z = take_items(first, A, b);
            if (z != expected || releases != 3 || retains != 2) return 3;
            if (refs[expected == B] != 2 || refs[expected != B] != 1) return 4;
            test_release(z);
            if (refs[0] != 1 || refs[1] != 1 || error) return 5;
        }
    }
    if (handle_length(A) != INT64_C(0x100000001)) return 6;
    if (!handle_fits(B, 7) || handle_fits(B, 8) || !handle_fits(A, INT64_MIN)) return 7;
    return error || lengths != 20 || retains != 2 || releases != 4;
}
