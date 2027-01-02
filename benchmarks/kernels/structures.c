// Tables, searches, sorting steps and bit sets.
#include "kernel.h"

// Linear probing in 1,024 slots of a key and a value. Key zero is empty.
KERNEL U hash_probe(const W *table, const W *keys, I n) {
    U sum = 0;
    for (I i = 0; i < n; i++) {
        W key = keys[i], slot = key * 0x9e3779b1 >> 22;
        while (table[slot * 2] != key && table[slot * 2] != 0) slot = (slot + 1) & 1023;
        sum += table[slot * 2 + 1];
    }
    return sum;
}
RUN(hash_probe) { return hash_probe(AT(W, 0), AT(W, 8192), n); }

// The number of smaller elements among 1,024 sorted ones, for n values.
KERNEL U binary_search(const W *sorted, const W *keys, I n) {
    U sum = 0;
    for (I i = 0; i < n; i++) {
        W key = keys[i];
        I low = 0, high = 1024;
        while (low < high) {
            I middle = (I)((U)(low + high) >> 1);
            if (sorted[middle] < key)
                low = middle + 1;
            else
                high = middle;
        }
        sum += (U)low;
    }
    return sum;
}
RUN(binary_search) { return binary_search(AT(W, 0), AT(W, 4096), n); }

// Smaller elements from the front, the others from the back.
KERNEL I partition_i32(int32_t *out, const int32_t *p, int32_t pivot, I n) {
    I low = 0, high = n;
    for (I i = 0; i < n; i++) {
        int32_t x = p[i];
        if (x < pivot) {
            out[low] = x;
            low++;
        } else {
            high--;
            out[high] = x;
        }
    }
    return low;
}
RUN(partition_i32) { return (U)partition_i32(AT(int32_t, 4096), AT(int32_t, 0), 0, n); }

// Replace the smallest of 63 elements n times, starting from zeros.
KERNEL W heap_replace(W *heap, const W *p, I n) {
    for (I i = 0; i < 63; i++) heap[i] = 0;
    for (I i = 0; i < n; i++) {
        W x = p[i];
        I at = 0;
        while (at * 2 + 2 < 63) {
            I child = at * 2 + 1;
            child = heap[child + 1] < heap[child] ? child + 1 : child;
            if (x <= heap[child]) break;
            heap[at] = heap[child];
            at = child;
        }
        heap[at] = x;
    }
    return heap[0];
}
RUN(heap_replace) { return heap_replace(AT(W, 4096), AT(W, 0), n); }

KERNEL void histogram_u8(W *counts, const B *p, I n) {
    for (I i = 0; i < 256; i++) counts[i] = 0;
    for (I i = 0; i < n; i++) counts[p[i]]++;
}
RUN(histogram_u8) { histogram_u8(AT(W, 4096), AT(B, 0), n); return 0; }

KERNEL void prefix_sum_u32(W *out, const W *p, I n) {
    W sum = 0;
    for (I i = 0; i < n; i++) {
        sum += p[i];
        out[i] = sum;
    }
}
RUN(prefix_sum_u32) { prefix_sum_u32(AT(W, 4096), AT(W, 0), n); return 0; }

// Store the intersection. The result is zero if it is empty.
KERNEL U intersect_u64(U *out, const U *a, const U *b, I n) {
    U any = 0;
    for (I i = 0; i < n; i++) {
        U both = a[i] & b[i];
        out[i] = both;
        any |= both;
    }
    return any;
}
RUN(intersect_u64) { return intersect_u64(AT(U, 8192), AT(U, 0), AT(U, 4096), n); }

// Two sorted arrays of n elements each.
KERNEL void merge_i32(int32_t *out, const int32_t *a, const int32_t *b, I n) {
    I i = 0, j = 0;
    while (i < n && j < n) {
        int32_t x = a[i], y = b[j];
        if (y < x) {
            out[i + j] = y;
            j++;
        } else {
            out[i + j] = x;
            i++;
        }
    }
    while (i < n) {
        out[i + n] = a[i];
        i++;
    }
    while (j < n) {
        out[j + n] = b[j];
        j++;
    }
}
RUN(merge_i32) { merge_i32(AT(int32_t, 4096), AT(int32_t, 0), AT(int32_t, 2048), n); return 0; }

// SELECT SUM(value) WHERE key < limit
KERNEL U filtered_sum(const int32_t *keys, const int32_t *values, int32_t limit, I n) {
    U sum = 0;
    for (I i = 0; i < n; i++)
        if (keys[i] < limit) sum += (U)(I)values[i];
    return sum;
}
RUN(filtered_sum) { return filtered_sum(AT(int32_t, 0), AT(int32_t, 4096), 0, n); }

// Follow a list of (next, value) pairs from node 0 until next is 0.
KERNEL U list_sum(const W *nodes) {
    U sum = 0;
    W at = 0;
    do {
        sum += nodes[at * 2 + 1];
        at = nodes[at * 2];
    } while (at != 0);
    return sum;
}
RUN(list_sum) { (void)n; return list_sum(AT(W, 0)); }
