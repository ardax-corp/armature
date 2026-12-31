// Each view and scalar retry must use the right vector and absolute index.
extern double weighted_delta(long, long, long, long, double);
extern double dot(long, long, long, long);
extern long shifted_dot(long, long, long, long, long, long);
extern long dot_int(long, long, long, long);

enum { count = 13, start = 3 };
static long data[2][count], length[2], available[2], layout[2];
static float packed[2][count];
static unsigned char bytes[2][count];
static long offset;
static long context, right, views, reads, first, retains, retained, panics, reason, site;
#define CTX ((long)&context)
#define ARGS CTX, (long)data[0], (long)data[right]

static long vector(long handle) {
    if (handle == (long)data[0]) return 0;
    if (handle == (long)data[1]) return 1;
    __builtin_trap();
}

long coil_native_len(long handle) {
    return length[vector(handle)];
}

long coil_native_view(long handle, long store, long *out) {
    long v = vector(handle);
    if (store || !out || views >= 2 || v != (views ? right : 0)) __builtin_trap();
    ++views;
    if (layout[v]) {
        out[0] = layout[v] == -3 ? (long)packed[v] :
                 layout[v] == -2 ? (long)bytes[v] : handle;
        out[1] = available[v];
    }
    return layout[v];
}

long coil_native_index(long ctx, long handle, long index) {
    long v = vector(handle);
    if (ctx != CTX || index < 0 || index >= length[v] ||
        index != first + reads / 2 + (reads % 2 ? offset : 0) ||
        v != (reads % 2 ? right : 0)) __builtin_trap();
    ++reads;
    return data[v][index];
}

long coil_native_rc(long ctx, long result, long how) {
    if (ctx != CTX || how || panics || retains++) __builtin_trap();
    retained = result;
    return 0;
}

long report_panic(long ctx, long code, long location) {
    if (ctx != CTX || panics++ || retains) __builtin_trap();
    reason = code;
    site = location;
    return 0;
}

static void reset(long first_read) {
    first = first_read;
    views = reads = retains = panics = 0;
    offset = 0;
    right = 1;
    for (long i = 0; i < 2; ++i) {
        length[i] = available[i] = count;
        layout[i] = 1;
    }
}

static int success(long value, long expected, long indexed) {
    return value == expected && !panics && retains == 1 && retained == expected &&
           reads == indexed;
}

static int failed(long value, long code, long location, long indexed) {
    return !value && !retains && panics == 1 && reason == code && site == location &&
           reads == indexed;
}

static long bits(double x) {
    union { double value; long word; } v = {.value = x};
    return v.word;
}

static int mixed(long wide) {
    // The full-width operand has a low bit that narrowing to F32 would lose.
    volatile double expected = 0.0, delta = 0.0;
    for (long i = start; i < count; ++i) {
        double x = packed[wide][i] + (i == start ? 0x1p-30 : 0.0);
        data[wide][i] = bits(x);
        volatile double term = x * packed[1 - wide][i];
        expected += term;
        volatile double diff = wide ? packed[0][i] - x : x - packed[1][i];
        volatile double weighted = diff * -0.75;
        delta += weighted;
    }
    reset(start);
    layout[1 - wide] = -3;
    if (bits(dot(ARGS, start)) != bits(expected) || views != 2 || reads || panics || retains)
        return 1;
    // Subtraction makes a swapped pair observable. Keep the invariant
    // weight live across the dispatch and every loop back edge.
    reset(start);
    layout[1 - wide] = -3;
    if (bits(weighted_delta(ARGS, start, -0.75)) != bits(delta) ||
        views != 2 || reads || panics || retains) return 3;
    // Both storage orders must restart at the original absolute index
    // when either input is short, unavailable or an unsupported layout.
    for (long side = 0; side < 2; ++side) {
        for (long mode = 0; mode < 3; ++mode) {
            reset(start);
            layout[1 - wide] = -3;
            if (mode == 0) available[side] = count - 1;
            else layout[side] = mode == 1 ? 0 : -2;
            if (bits(dot(ARGS, start)) != bits(expected) || panics || retains ||
                views != (mode == 0 ? 2 : side + 1) || reads != 2 * (count - start))
                return 2;
        }
    }
    data[wide][start] = bits(packed[wide][start]);
    return 0;
}

static void byte_views(int mask, long shift, long retry) {
    reset(retry);
    offset = shift;
    length[0] = available[0] = count - shift;
    for (int v = 0; v < 2; ++v)
        if (mask & (1 << v)) layout[v] = -2;
}

static int byte_dots(void) {
    for (int mask = 1; mask <= 3; ++mask) {
        for (long shift = 0; shift <= 2; shift += 2) {
            for (long i = 0; i < count; ++i) {
                bytes[0][i] = (unsigned char)(255 - 17 * (i - start));
                bytes[1][i] = (unsigned char)(128 + 37 * (i - start));
                // Make accidental narrowing of a word operand observable.
                data[0][i] = mask & 1 ? bytes[0][i] : i - 0x100000000L;
                data[1][i] = mask & 2 ? bytes[1][i] : i + 0x100000000L;
            }
            long end = count - shift, scale = shift ? -3 : 0;
            long expected = shift ? 7 : 0;
            for (long i = start; i < end; ++i)
                expected += (data[0][i] + scale) * data[1][i + shift];
            // A short descriptor on either side restarts both reads.
            for (int short_side = -1; short_side < 2; ++short_side) {
                byte_views(mask, shift, start);
                if (short_side >= 0) --available[short_side];
                long result = shift ? shifted_dot(ARGS, start, shift, scale) : dot_int(ARGS, start);
                if (views != 2 || !success(result, expected, short_side < 0 ? 0 : 2 * (end - start)))
                    return 19;
            }
            if (mask == 3) continue;
            int narrow = mask == 1 ? 0 : 1;
            // Make the multiply fail, then only the accumulation. The
            // latter needs every prior unit of the prefix to overflow.
            for (long lane = start + 1; lane < end; ++lane) {
                for (int multiply = 0; multiply <= 1; ++multiply) {
                    for (int i = 0; i < count; ++i)
                        bytes[narrow][i] = data[0][i] = data[1][i] = 1;
                    long n = lane + (narrow ? shift : 0);
                    bytes[narrow][n] = data[narrow][n] = multiply ? 255 : 1;
                    long prefix = (shift ? 7 : 0) + lane - start;
                    data[1 - narrow][lane + (narrow ? 0 : shift)] =
                        0x7fffffffffffffffL - (multiply ? 0 : prefix - 1);
                    byte_views(mask, shift, lane);
                    long result = shift ? shifted_dot(ARGS, start, shift, 0) : dot_int(ARGS, start);
                    if (views != 2 || !failed(result, 1, (shift ? 14 : 6) - multiply, 2))
                        return 20;
                }
            }
        }
    }
    return 0;
}

int main(void) {
    long sum = 0, squares = 0;
    for (long i = 0; i < count; ++i) {
        data[0][i] = i - 5;
        data[1][i] = 2 * i + 1;
        if (i >= start) {
            sum += data[0][i] * data[1][i];
            squares += data[0][i] * data[0][i];
        }
    }
    reset(start);
    if (!success(dot_int(ARGS, start), sum, 0) || views != 2) return 1;
    reset(start);
    right = 0;
    if (!success(dot_int(ARGS, start), squares, 0) || views != 2) return 2;
    reset(count);
    if (!success(dot_int(ARGS, count), 0, 0) || views) return 3;

    // Declining either view, or supplying one too short, must restart
    // both inputs at the start without committing a partial sum.
    for (long v = 0; v < 2; ++v) {
        reset(start);
        layout[v] = 0;
        if (!success(dot_int(ARGS, start), sum, 2 * (count - start)) || views != v + 1) return 4;
        reset(start);
        layout[v] = -3;
        if (!success(dot_int(ARGS, start), sum, 2 * (count - start)) || views != v + 1) return 17;
        reset(start);
        available[v] = count - 1;
        if (!success(dot_int(ARGS, start), sum, 2 * (count - start)) || views != 2) return 5;
    }
    reset(start);
    length[1] = 7;
    if (!failed(dot_int(ARGS, start), 5, 4, 2 * (7 - start) + 1) || views) return 6;
    reset(0);
    if (!failed(dot_int(ARGS, -1), 5, 3, 0) || views) return 7;

    // A nonzero right offset and a live invariant must survive every
    // iteration. Shortening the left view forces the same scalar inputs.
    long shifted = 7;
    for (long i = start; i < count - 2; ++i)
        shifted += (data[0][i] - 3) * data[1][i + 2];
    for (long missing = 0; missing <= 1; ++missing) {
        reset(start);
        offset = 2;
        length[0] -= 2;
        available[0] -= 2 + missing;
        if (!success(shifted_dot(ARGS, start, offset, -3), shifted,
                     missing * 2 * (count - 2 - start)) || views != 2) return 15;
    }

    // A view that covers the logical end but misses the shifted last
    // element must also decline before committing the first pair.
    reset(start);
    offset = 2;
    length[0] -= 2;
    available[1] -= 1;
    if (!success(shifted_dot(ARGS, start, offset, -3), shifted,
                 2 * (count - 2 - start)) || views != 2) return 16;

    // The accumulator prefix survives a failed add. Retrying with a
    // zero accumulator would incorrectly accept MAX on its own.
    for (long i = 0; i < count; ++i) data[0][i] = data[1][i] = 1;
    for (long lane = start; lane < count; ++lane) {
        data[0][lane] = 0x7fffffffffffffffL;
        data[1][lane] = 2;
        reset(lane);
        if (!failed(dot_int(ARGS, start), 1, 5, 2) || views != 2) return 8;
        data[1][lane] = 1;
        if (lane != start) {
            reset(lane);
            if (!failed(dot_int(ARGS, start), 1, 6, 2) || views != 2) return 9;
        }
        data[0][lane] = 1;
    }

    int byte_result = byte_dots();
    if (byte_result) return byte_result;
    volatile double total = 0.0, norm = 0.0;
    for (long i = 0; i < count; ++i) {
        packed[0][i] = (float)(i - 7) * 0.7f;
        packed[1][i] = (float)(i + 1) * -0.3f;
        double a = packed[0][i], b = packed[1][i];
        data[0][i] = bits(a);
        data[1][i] = bits(b);
        if (i >= start) {
            volatile double term = a * b, square = a * a;
            total += term;
            norm += square;
        }
    }
    for (long state = 1; state >= -3; state -= 4) {
        reset(start);
        layout[0] = layout[1] = state;
        if (bits(dot(ARGS, start)) != bits(total) || views != 2 || reads || panics || retains)
            return 10;
        reset(start);
        right = 0;
        layout[0] = state;
        if (bits(dot(ARGS, start)) != bits(norm) || views != 2 || reads || panics || retains)
            return 11;
    }
    if (mixed(0)) return 12;
    if (mixed(1)) return 18;
    // Keep source-order addition even when reassociation would preserve a lost unit.
    for (long i = 0; i < count; ++i) {
        data[0][i] = bits(0.0);
        data[1][i] = bits(1.0);
    }
    data[0][start] = bits(0x1p54);
    data[0][start + 1] = bits(1.0);
    data[0][start + 2] = bits(-0x1p54);
    data[0][start + 3] = bits(1.0);
    reset(start);
    if (dot(ARGS, start) != 1.0 || views != 2 || reads || panics || retains) return 14;
    reset(start);
    length[1] = start;
    if (!failed(bits(dot(ARGS, start)), 5, 1, 1) || views) return 13;
    return 0;
}
