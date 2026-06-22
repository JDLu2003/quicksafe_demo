#ifndef QS_RUNTIME_H
#define QS_RUNTIME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

void *qs_isolated_malloc(size_t size);
void qs_isolated_free(void *ptr);
void qs_free(void *ptr);
int qs_is_isolated(void *ptr);
size_t qs_page_size(void);
void qs_install_segv_handler(void);

#ifdef __cplusplus
}
#endif

#endif
