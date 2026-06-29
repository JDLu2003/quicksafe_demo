#include <stdio.h>
#include <stdlib.h>
#include <string.h>

__attribute__((noinline)) void *project_malloc(size_t size) {
  return malloc(size);
}

__attribute__((noinline)) void untouched_allocation(void) {
  char *other = (char *)project_malloc(64);
  if (!other) {
    abort();
  }
  memset(other, 'O', 64);
  free(other);
}

int main(void) {
  untouched_allocation();

  char *target = (char *)project_malloc(64);
  if (!target) {
    return 1;
  }
  memset(target, 'T', 64);
  target[64] = '!';
  free(target);
  printf("unreachable\n");
  return 0;
}
