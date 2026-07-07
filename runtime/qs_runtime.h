#ifndef QS_RUNTIME_H
#define QS_RUNTIME_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* 对象放置模式 */
#define QS_MODE_UNDERFLOW 0
#define QS_MODE_OVERFLOW  1

/* 保留 API（向后兼容） */
void *qs_isolated_malloc(size_t size);
void qs_isolated_free(void *ptr);
void qs_free(void *ptr);
void *qs_realloc(void *ptr, size_t size);
int qs_is_isolated(void *ptr);
size_t qs_page_size(void);
void qs_install_segv_handler(void);
void qs_set_runtime_log_enabled(int enabled);

typedef void (*qs_signal_reporter_t)(int sig, void *fault_addr);
void qs_set_signal_reporter(qs_signal_reporter_t reporter);

/* 新增 API */
void *qs_isolated_malloc_mode(size_t size, int mode);
void qs_set_multi_quarantine_capacity(size_t cap);
int qs_in_guard_region(const void *ptr);
int qs_protect_range(void *addr, size_t size);
void *qs_isolated_global(size_t size);

/* LTO 栈对象提升 API */
void *guard_malloc(size_t size, int mode);
void guard_free(void *ptr);

/* MTE tagging 后端 API */
void *qs_mte_malloc(size_t size);
void qs_mte_free(void *ptr);

#ifdef __cplusplus
}
#endif

#endif
