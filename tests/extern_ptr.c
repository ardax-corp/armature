#include <stdint.h>
#include <stddef.h>

extern int32_t *lookup(int32_t *, int64_t);
extern int64_t read_offset(int64_t);

static int32_t cells[] = {INT32_MIN, 0, INT32_MAX};

int32_t *first_cell(void) {
    return cells;
}

int32_t *offset_cell(int32_t *base, int64_t offset) {
    if (!base || offset < 0 || offset >= 3) return NULL;
    return base + offset;
}

int32_t read_cell(int32_t *cell) {
    return cell ? *cell : -1;
}

int main(void) {
    int32_t local[] = {4, 8, 12};
    for (int i = 0; i < 3; ++i) {
        if (lookup(local, i) != &local[i]) return 1;
        if (read_offset(i) != cells[i]) return 2;
    }
    if (lookup(NULL, 0) || lookup(local, -1)) return 3;
    if (read_offset(3) != -1) return 4;
    return 0;
}
