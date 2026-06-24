#include <stdlib.h>
#include <string.h>
#include <stdio.h>

int main(void) {
    char *buf = (char *)malloc(64);
    if (!buf) return 1;

    char target_stack[4096];

    memset(buf, 'A', 64);
    memset(target_stack, 'B', 4096);

    free(buf);

    printf("test passed\n");
    return 0;
}
