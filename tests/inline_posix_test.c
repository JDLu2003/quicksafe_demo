#include <errno.h>
#include <stdlib.h>
#include <string.h>

static inline __attribute__((always_inline)) void *project_inline_aligned_malloc(size_t size) {
  void *block = NULL;
  int res = posix_memalign(&block, 32, size);
  if (block == NULL || res != 0) {
    return NULL;
  }
  return block;
}

int main(void) {
  char *target = (char *)project_inline_aligned_malloc(64);
  if (!target) {
    return ENOMEM;
  }
  memset(target, 'I', 64);
  target[64] = '!';
  free(target);
  return 0;
}
