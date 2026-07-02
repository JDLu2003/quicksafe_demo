#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(void) {
  char *buf = (char *)malloc(32);
  if (!buf) return 2;

  strcpy(buf, "quick-safe");
  buf = (char *)realloc(buf, 96);
  if (!buf) return 3;

  if (strcmp(buf, "quick-safe") != 0) return 4;
  buf[95] = '!';
  free(buf);
  return 0;
}
