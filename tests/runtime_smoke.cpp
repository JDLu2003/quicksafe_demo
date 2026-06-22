#include "../runtime/qs_runtime.h"

#include <assert.h>
#include <stdlib.h>
#include <string.h>

int main() {
  void *ordinary = malloc(32);
  assert(ordinary != nullptr);
  assert(qs_is_isolated(ordinary) == 0);
  qs_free(ordinary);

  size_t page = qs_page_size();
  char *isolated = static_cast<char *>(qs_isolated_malloc(page));
  assert(isolated != nullptr);
  assert(qs_is_isolated(isolated) == 1);
  memset(isolated, 0x41, page);
  qs_free(isolated);
  qs_isolated_free(isolated);
  qs_free(nullptr);
  return 0;
}
