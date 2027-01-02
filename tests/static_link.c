#include <stdio.h>
#include <string.h>

void *copy_called(void *to, const void *from, size_t n);
void *(*copy_named(void))(void *, const void *, size_t);

int main(void) {
    char first[16] = "", second[16] = "";
    if (copy_called(first, "armature", 9) != first || strcmp(first, "armature")) return 1;
    if (copy_named()(second, first, 9) != second || strcmp(second, "armature")) return 2;
    return puts("static link") < 0;
}
