// Inputs are borrowed in expression order, then the destination is
// borrowed for writing. Scalar hooks must resume at the uncommitted lane.
#if defined(__linux__) && __STDC_HOSTED__
#define _GNU_SOURCE
#include <sys/mman.h>
#include <unistd.h>
static unsigned char *guarded[3];
#endif
extern long shifted_copy(long, long, long, long, long);
extern long shifted_map(long, long, long, long, long);
extern long delta_total(long, long, long, long, long);
extern long delta_map(long, long, long, long, long);

enum { count = 11, start = 2, shift = 2, bias = 7 };
static long data[3][count + shift], lengths[3], expected[count];
// Keep the first byte unaligned and surround each packed view with sentinels.
static unsigned char bytes[3][count + shift + 9];
static long packed[3], prior[count], widened;
static long context, output, inputs, first, views, decline, state;
static long reads, writes, panics, site, reason, retains, retained;
#define CTX ((long)&context)
#define OUT ((long)data[output])
#define A ((long)data[1])
#define B ((long)data[2])

static long element(long v, long i) {
    return packed[v] ? bytes[v][1 + i] : data[v][i];
}

long coil_native_len(long handle) {
    for (long i = 0; i < 3; ++i)
        if (handle == (long)data[i]) return lengths[i];
    __builtin_trap();
}

long coil_native_view(long handle, long store, long *out) {
    if (!out || views > inputs || store != (views == inputs) ||
        handle != (store ? OUT : views ? B : A)) __builtin_trap();
    long v = store ? output : views ? 2 : 1;
    long layout = packed[v] ? -2 : 1;
    long result = views++ == decline ? state : layout;
    if (result) {
        out[0] = packed[v] ? (long)&bytes[v][1] : handle;
#if defined(__linux__) && __STDC_HOSTED__
        if (guarded[v]) out[0] = (long)guarded[v];
#endif
        out[1] = coil_native_len(handle) - (result == 2);
    }
    return result == 2 ? layout : result;
}

long coil_native_index(long ctx, long handle, long i) {
    if (ctx != CTX || panics || i != first + writes + (inputs == 1 ? shift : 0) ||
        i >= coil_native_len(handle) || handle != (reads % inputs ? B : A) ||
        reads >= (writes + 1) * inputs) __builtin_trap();
    ++reads;
    return element(handle == A ? 1 : 2, i);
}

long coil_native_store_index(long ctx, long handle, long i, long value) {
    if (ctx != CTX || panics || handle != OUT || i != first + writes || i >= lengths[output] ||
        reads != (writes + 1) * inputs || expected[i] != value) __builtin_trap();
    ++writes;
    if (packed[output]) {
        // A failed fast store cannot publish a truncated byte, even
        // briefly. Widening also invalidates a read view of this handle.
        if (element(output, i) != prior[i]) __builtin_trap();
        if (value >= 0 && value <= 255) {
            bytes[output][1 + i] = (unsigned char)value;
            return value;
        }
        for (long j = 0; j < count; ++j) {
            data[output][j] = element(output, j);
            bytes[output][1 + j] = 0xcc;
        }
        packed[output] = 0;
        widened = i;
    }
    data[output][i] = value;
    return value;
}

long coil_native_rc(long ctx, long value, long action) {
    if (ctx != CTX || action || panics || retains++) __builtin_trap();
    retained = value;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++ || retains) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

static void reset(long sources, long dest) {
    output = dest;
    inputs = sources;
    first = start;
    decline = -1;
    packed[0] = packed[1] = packed[2] = 0;
    widened = -1;
    writes = reads = views = panics = retains = 0;
    lengths[0] = lengths[2] = count;
    lengths[1] = count + (sources == 1 ? shift : 0);
    for (long i = 0; i < count + shift; ++i) {
        data[0][i] = -99;
        data[1][i] = 3 * i - 4;
        data[2][i] = 2 * i + 5;
    }
    for (long i = 0; i < count; ++i)
        expected[i] = i < start ? data[dest][i] :
                      sources == 1 ? data[1][i + shift] + bias : data[1][i] - data[2][i];
}

static long run(void) {
    return inputs == 1 ? shifted_map(CTX, OUT, A, start, bias) :
                         delta_map(CTX, OUT, A, B, start);
}

static int completed(long value, long result, long indexed) {
    if (value != result || panics || retains != 1 || retained != result ||
        writes != indexed || reads != indexed * inputs) return 0;
    for (long i = 0; i < count; ++i)
        if (element(output, i) != expected[i]) return 0;
    return 1;
}

static int success(long value, long indexed) {
    return completed(value, count, indexed);
}

static int failed(long value, long code, long location, long lane, long loaded) {
    if (value || retains || panics != 1 || reason != code || site != location ||
        writes != lane - first || reads != loaded) return 0;
    for (long i = 0; i < count; ++i)
        if (data[0][i] != (i < lane ? expected[i] : -99)) return 0;
    return 1;
}

static void byte_case(long n, long dest, long mask) {
    reset(n, dest);
    for (long v = 0; v <= n; ++v) {
        packed[v] = (mask >> v) & 1;
        for (long i = 0; i < (long)sizeof bytes[v]; ++i) bytes[v][i] = 0xad;
        for (long i = 0; i < lengths[v]; ++i) {
            long x = v == 0 ? 99 : v == 1 ? 180 + i : 130 - i;
            // Both maps reach 255. The paired map also reaches zero.
            if (v == 1 && i == start + (n == 1 ? shift : 0)) x = n == 1 ? 248 : 255;
            if (v == 2 && i == start) x = 0;
            if (n == 2 && i == start + 1) x = 250;
            data[v][i] = packed[v] ? -1 : x;
            bytes[v][i + 1] = (unsigned char)x;
        }
    }
    for (long i = 0; i < count; ++i) {
        prior[i] = element(dest, i);
        expected[i] = i < start ? prior[i] : n == 1 ? element(1, i + shift) + bias :
                                                       element(1, i) - element(2, i);
    }
}

static int intact(void) {
    for (long v = 0; v <= inputs; ++v) {
        if (bytes[v][0] != 0xad) return 0;
        for (long i = lengths[v] + 1; i < (long)sizeof bytes[v]; ++i)
            if (bytes[v][i] != 0xad) return 0;
    }
    return 1;
}

#if defined(__linux__) && __STDC_HOSTED__
// Put each input and the output directly before an inaccessible page.
// A speculative full-word read at the last byte must fault here.
static int page_ends(void) {
    long page = sysconf(_SC_PAGESIZE);
    if (page < count + shift) return 15;
    unsigned char *base = mmap(0, 6 * page, PROT_READ | PROT_WRITE,
                               MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (base == MAP_FAILED) return 16;
    for (long v = 0; v < 3; ++v)
        if (mprotect(base + (2 * v + 1) * page, page, PROT_NONE)) return 17;
    for (long n = 1; n <= 2; ++n) {
        byte_case(n, 0, 7);
        for (long v = 0; v <= n; ++v) {
            guarded[v] = base + (2 * v + 1) * page - lengths[v];
            for (long i = 0; i < lengths[v]; ++i) guarded[v][i] = element(v, i);
        }
        if (run() != count || views != n + 1 || reads || writes || panics) return 18;
        for (long i = 0; i < count; ++i)
            if (guarded[0][i] != expected[i]) return 19;
    }
    for (long v = 0; v < 3; ++v) guarded[v] = 0;
    return munmap(base, 6 * page) ? 20 : 0;
}
#endif

static int byte_stores(void) {
    for (long n = 1; n <= 2; ++n) {
        for (long mask = 0; mask < (1L << (n + 1)); ++mask) {
            byte_case(n, 0, mask);
            if (!success(run(), 0) || views != n + 1 || !intact()) return 9;
            for (long side = 0; side <= n; ++side) {
                byte_case(n, 0, mask);
                decline = side;
                state = 2;
                if (!success(run(), count - start) || views != n + 1 ||
                    widened != -1 || !intact()) return 10;
            }
        }
        // A shifted 249 + 7 gives 256. A paired 0 - 1 gives -1.
        // Each must retry at exactly this lane and widen once.
        for (long lane = start; lane < count; ++lane) {
            long dest = n == 1 ? 0 : 1 + (lane & 1);
            byte_case(n, dest, 7);
            first = lane;
            if (n == 1) {
                bytes[1][1 + lane + shift] = 249;
                expected[lane] = 256;
            } else {
                bytes[1][1 + lane] = 0;
                bytes[2][1 + lane] = 1;
                prior[lane] = element(dest, lane);
                expected[lane] = -1;
            }
            if (!success(run(), count - lane) || views != n + 1 ||
                widened != lane || !intact()) return 11;
        }
        // Signed overflow takes priority over widening. Leave the failed
        // lane and every subsequent byte untouched.
        byte_case(n, 0, 5);
        first = start + 3;
        const long max = 0x7fffffffffffffffL;
        data[1][first + (n == 1 ? shift : 0)] = n == 1 ? max : -max - 1;
        if (run() || views != n + 1 || reads != n || writes || retains || panics != 1 ||
            reason != 1 || site != (n == 1 ? 4 : 9) || widened != -1 || !intact()) return 12;
        for (long i = 0; i < count; ++i)
            if (element(0, i) != (i < first ? expected[i] : prior[i])) return 13;
    }
    for (long dest = 1; dest <= 2; ++dest) {
        byte_case(2, dest, 7);
        if (!success(run(), 0) || views != 3 || !intact()) return 14;
    }
    return 0;
}

// Read both inputs before the destination can alias and replace one.
// The reduction uses their sum, while the store uses their difference.
static int summed(long indexed) {
    long total = 0;
    for (long i = start; i < count; ++i) total += element(1, i) + element(2, i);
    long got = delta_total(CTX, OUT, A, B, start);
    return completed(got, total, indexed) && views == 3;
}

static int store_and_reduce(void) {
    for (long mask = 0; mask < 8; ++mask) {
        for (long dest = 0; dest <= 2; ++dest) {
            byte_case(2, dest, mask);
            if (!summed(0) || widened != -1 || !intact()) return 21;
        }
        for (long side = 0; side < 3; ++side) {
            byte_case(2, 0, mask);
            decline = side;
            state = 2;
            if (!summed(count - start) || widened != -1 || !intact()) return 22;
        }
    }
    // A widening store invalidates the aliased input view. Resume both
    // expressions with the original operands and the accumulated prefix.
    for (long lane = start; lane < count; ++lane) {
        byte_case(2, 1 + (lane & 1), 7);
        first = lane;
        bytes[1][1 + lane] = 9;
        bytes[2][1 + lane] = 10;
        prior[lane] = element(output, lane);
        expected[lane] = -1;
        if (!summed(count - lane) || widened != lane || !intact()) return 23;
    }
    // The failed lane must be replayed once. Subtraction traps before
    // the store. A fault in either addition leaves that store visible.
    const long max = 0x7fffffffffffffffL;
    for (long trap = 14; trap <= 16; ++trap) {
        for (long dest = 0; dest <= 2; ++dest) {
            byte_case(2, dest, 1);
            first = start + 3;
            long x = trap == 14 ? -max - 1 : (1L << 62);
            long y = trap == 14 ? 1 : trap == 15 ? x : x - 1;
            data[1][first] = x;
            data[2][first] = y;
            prior[first] = element(dest, first);
            if (trap != 14) expected[first] = x - y;
            long got = delta_total(CTX, OUT, A, B, start);
            if (got || views != 3 || reads != 2 || writes != (trap != 14) || retains ||
                panics != 1 || reason != 1 || site != trap || widened != -1 || !intact()) return 24;
            for (long i = 0; i < count; ++i)
                if (element(dest, i) != (i < first + writes ? expected[i] : prior[i])) return 25;
        }
    }
    return 0;
}

int main(void) {
    const long max = 0x7fffffffffffffffL;
    // A shared offset is not necessarily zero. A negative logical start
    // can still name the first physical element of both vectors.
    for (long from = -shift; from <= 0; ++from) {
        reset(1, 0);
        for (long i = 0; i < count; ++i)
            expected[i] = i < from + shift ? -99 : data[1][i];
        if (!completed(shifted_copy(CTX, OUT, A, from, count - shift), count - shift, 0) ||
            views != 2) return 40;
    }
    reset(1, 0);
    if (shifted_copy(CTX, OUT, A, max - 1, max) || views || reads || writes || retains ||
        panics != 1 || reason != 1 || site != 46) return 41;
    for (long n = 1; n <= 2; ++n) {
        reset(n, 0);
        if (!success(run(), 0) || views != n + 1) return 1;
        // A short shifted view still covers count words. The last read
        // needs count + shift, so no partial writes may precede fallback.
        for (long side = 0; side <= n; ++side) {
            for (long mode = 0; mode <= 2; ++mode) {
                reset(n, 0);
                decline = side;
                state = mode == 1 ? -3 : mode;
                if (!success(run(), count - start) ||
                    views != (state == 2 ? n + 1 : side + 1)) return 2;
            }
        }
        // Overflow stops the fast path before the store. Only this lane
        // needs replay through the checked scalar continuation.
        for (long lane = start; lane < count; ++lane) {
            reset(n, 0);
            first = lane;
            if (n == 1) data[1][lane + shift] = max;
            else data[1][lane] = -max - 1;
            if (!failed(run(), 1, n == 1 ? 4 : 9, lane, n) || views != n + 1) return 3;
        }
    }
    for (long dest = 1; dest <= 2; ++dest) {
        reset(2, dest);
        if (!success(run(), 0) || views != 3) return 4;
    }
    reset(2, 0);
    if (!summed(0)) return 8;
    int status = store_and_reduce();
    if (status) return status;
    // Logical bounds fail before borrowing any views. The scalar tail
    // writes every preceding result and checks inputs before the output.
    reset(1, 0);
    lengths[1]--;
    if (!failed(run(), 5, 0, count - 1, count - 1 - start) || views) return 5;
    reset(2, 0);
    lengths[0]--;
    if (!failed(run(), 5, 8, count - 1, 2 * (count - start)) || views) return 6;
    reset(2, 0);
    lengths[2]--;
    if (!failed(run(), 5, 7, count - 1, 2 * (count - start) - 1) || views) return 7;
#if defined(__linux__) && __STDC_HOSTED__
    int boundary = page_ends();
    if (boundary) return boundary;
#endif
    return byte_stores();
}
