#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((noinline)) void *project_aligned_malloc(size_t size) {
  void *block = NULL;
  int res = posix_memalign(&block, 32, size);
  if (block == NULL || res != 0) {
    return NULL;
  }
  return block;
}

int main(void) {
  char *target = (char *)project_aligned_malloc(64);
  if (!target) {
    return ENOMEM;
  }
  memset(target, 'P', 64);
  target[64] = '!';
  free(target);
  printf("unreachable\n");
  return 0;
}
