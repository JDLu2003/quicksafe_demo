#include "../runtime/qs_runtime.h"

#include <assert.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/wait.h>
#include <unistd.h>

static int g_count = 0;
static int g_pass = 0;

static void test_start(const char *name) {
  g_count++;
  fprintf(stderr, "\nTEST: %s\n", name);
}

static void test_ok() {
  g_pass++;
  fprintf(stderr, "  -> PASS\n");
}

// fork 子进程执行 fn，期望子进程因 SIGSEGV 退出（handler exit 111 或被信号终止）
static int expect_fault(void (*fn)(void *), void *arg) {
  fflush(stderr);
  pid_t pid = fork();
  if (pid == 0) {
    fn(arg);
    _exit(0);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  if (WIFEXITED(status) && WEXITSTATUS(status) == 111) return 1;
  if (WIFSIGNALED(status) && WTERMSIG(status) == SIGSEGV) return 1;
  return 0;
}

// fork 子进程执行 fn，期望正常退出（exit code 0）
static int expect_ok(void (*fn)(void *), void *arg) {
  fflush(stderr);
  pid_t pid = fork();
  if (pid == 0) {
    fn(arg);
    _exit(0);
  }
  int status = 0;
  waitpid(pid, &status, 0);
  return WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

// ===== 1. 基本分配释放 =====
static void test_basic_alloc_free() {
  test_start("basic-alloc-free");
  char *p = static_cast<char *>(qs_isolated_malloc(100));
  assert(p != nullptr);
  assert(qs_is_isolated(p) == 1);
  assert(qs_in_guard_region(p) == 1);
  memset(p, 0x41, 100);
  assert(p[0] == 'A');
  assert(p[99] == 'A');
  qs_free(p);
  test_ok();
}

// ===== 2. 普通对象分派 =====
static void test_ordinary_dispatch() {
  test_start("ordinary-dispatch");
  void *p = malloc(64);
  assert(p != nullptr);
  assert(qs_is_isolated(p) == 0);
  assert(qs_in_guard_region(p) == 0);
  qs_free(p);
  test_ok();
}

// ===== 3. 空指针释放 =====
static void test_null_free() {
  test_start("null-free");
  qs_free(nullptr);
  qs_isolated_free(nullptr);
  test_ok();
}

// ===== 4. 单页对象正常访问 =====
static void single_page_ok_fn(void *) {
  volatile char *p =
      static_cast<volatile char *>(qs_isolated_malloc(100));
  if (!p) _exit(1);
  for (int i = 0; i < 100; ++i) p[i] = static_cast<char>(i);
  qs_free(const_cast<char *>(p));
  _exit(0);
}

static void test_single_page_ok() {
  test_start("single-page-ok");
  assert(expect_ok(single_page_ok_fn, nullptr));
  test_ok();
}

// ===== 5. Underflow 模式越界（buf[-1] 触发 SIGSEGV） =====
static void underflow_fault_fn(void *) {
  volatile char *p = static_cast<volatile char *>(
      qs_isolated_malloc_mode(100, QS_MODE_UNDERFLOW));
  if (!p) _exit(1);
  p[-1] = 'x';
  _exit(0);
}

static void test_underflow_fault() {
  test_start("underflow-fault");
  assert(expect_fault(underflow_fault_fn, nullptr));
  test_ok();
}

// ===== 6. Overflow 模式越界（buf[size] 触发 SIGSEGV） =====
static void overflow_fault_fn(void *) {
  volatile char *p = static_cast<volatile char *>(
      qs_isolated_malloc_mode(100, QS_MODE_OVERFLOW));
  if (!p) _exit(1);
  p[100] = 'x';
  _exit(0);
}

static void test_overflow_fault() {
  test_start("overflow-fault");
  assert(expect_fault(overflow_fault_fn, nullptr));
  test_ok();
}

// ===== 7. 多页对象正常访问 =====
static void multi_page_ok_fn(void *) {
  size_t page = qs_page_size();
  volatile char *p =
      static_cast<volatile char *>(qs_isolated_malloc(page * 2));
  if (!p) _exit(1);
  for (size_t i = 0; i < page * 2; ++i) p[i] = 'x';
  qs_free(const_cast<char *>(p));
  _exit(0);
}

static void test_multi_page_ok() {
  test_start("multi-page-ok");
  assert(expect_ok(multi_page_ok_fn, nullptr));
  test_ok();
}

// ===== 8. 多页对象越界（访问右侧 guard page） =====
static void multi_page_overflow_fn(void *) {
  size_t page = qs_page_size();
  volatile char *p =
      static_cast<volatile char *>(qs_isolated_malloc(page * 2));
  if (!p) _exit(1);
  p[page * 2] = 'x';
  _exit(0);
}

static void test_multi_page_overflow() {
  test_start("multi-page-overflow");
  assert(expect_fault(multi_page_overflow_fn, nullptr));
  test_ok();
}

// ===== 9. UAF（释放后访问触发 SIGSEGV） =====
static void uaf_fault_fn(void *) {
  volatile char *p = static_cast<volatile char *>(qs_isolated_malloc(100));
  if (!p) _exit(1);
  p[0] = 'A';
  qs_free(const_cast<char *>(p));
  p[0] = 'B';
  _exit(0);
}

static void test_uaf_fault() {
  test_start("uaf-fault");
  assert(expect_fault(uaf_fault_fn, nullptr));
  test_ok();
}

// ===== 10. Double-free（重复释放不崩溃） =====
static void double_free_fn(void *) {
  void *p = qs_isolated_malloc(100);
  if (!p) _exit(1);
  qs_isolated_free(p);
  qs_isolated_free(p);
  _exit(0);
}

static void test_double_free() {
  test_start("double-free");
  assert(expect_ok(double_free_fn, nullptr));
  test_ok();
}

// ===== 11. qs_free 混合释放 =====
static void mixed_free_fn(void *) {
  void *iso = qs_isolated_malloc(100);
  void *ord = malloc(64);
  if (!iso || !ord) _exit(1);
  qs_free(iso);
  qs_free(ord);
  _exit(0);
}

static void test_mixed_free() {
  test_start("mixed-free");
  assert(expect_ok(mixed_free_fn, nullptr));
  test_ok();
}

// ===== 12. 单页 quarantine 复用 =====
static void single_quarantine_fn(void *) {
  void *ptrs[20];
  for (int i = 0; i < 20; ++i) {
    ptrs[i] = qs_isolated_malloc(100);
    if (!ptrs[i]) _exit(1);
  }
  for (int i = 0; i < 20; ++i) {
    qs_free(ptrs[i]);
  }
  for (int i = 0; i < 20; ++i) {
    ptrs[i] = qs_isolated_malloc(100);
    if (!ptrs[i]) _exit(1);
    if (!qs_is_isolated(ptrs[i])) _exit(2);
    qs_free(ptrs[i]);
  }
  _exit(0);
}

static void test_single_quarantine() {
  test_start("single-quarantine");
  assert(expect_ok(single_quarantine_fn, nullptr));
  test_ok();
}

// ===== 13. 多页 ring quarantine =====
static void multi_quarantine_fn(void *) {
  size_t page = qs_page_size();
  qs_set_multi_quarantine_capacity(3);
  void *ptrs[5];
  for (int i = 0; i < 5; ++i) {
    ptrs[i] = qs_isolated_malloc(page * 2);
    if (!ptrs[i]) _exit(1);
  }
  for (int i = 0; i < 5; ++i) {
    qs_free(ptrs[i]);
  }
  for (int i = 0; i < 5; ++i) {
    ptrs[i] = qs_isolated_malloc(page * 2);
    if (!ptrs[i]) _exit(1);
    qs_free(ptrs[i]);
  }
  _exit(0);
}

static void test_multi_quarantine() {
  test_start("multi-quarantine");
  assert(expect_ok(multi_quarantine_fn, nullptr));
  test_ok();
}

// ===== 14. 并发测试 =====
struct ThreadArg {
  int id;
  int iterations;
};

static void *concurrent_worker(void *raw) {
  ThreadArg *arg = static_cast<ThreadArg *>(raw);
  for (int i = 0; i < arg->iterations; ++i) {
    void *p = qs_isolated_malloc(128);
    if (p) {
      memset(p, arg->id, 128);
      qs_free(p);
    }
    void *q = qs_isolated_malloc(8192);
    if (q) {
      memset(q, arg->id, 8192);
      qs_free(q);
    }
    void *r = malloc(64);
    if (r) {
      memset(r, arg->id, 64);
      qs_free(r);
    }
  }
  return nullptr;
}

static void concurrent_fn(void *) {
  const int N = 8;
  pthread_t tids[N];
  ThreadArg args[N];
  for (int i = 0; i < N; ++i) {
    args[i].id = i;
    args[i].iterations = 50;
    pthread_create(&tids[i], nullptr, concurrent_worker, &args[i]);
  }
  for (int i = 0; i < N; ++i) {
    pthread_join(tids[i], nullptr);
  }
  _exit(0);
}

static void test_concurrent() {
  test_start("concurrent");
  assert(expect_ok(concurrent_fn, nullptr));
  test_ok();
}

// ===== 15. Global API =====
static void global_fn(void *) {
  void *p = qs_isolated_global(256);
  if (!p) _exit(1);
  if (qs_is_isolated(p) != 1) _exit(2);
  memset(p, 0x42, 256);
  qs_free(p);
  _exit(0);
}

static void test_global() {
  test_start("global-api");
  assert(expect_ok(global_fn, nullptr));
  test_ok();
}

// ===== 16. qs_protect_range =====
static void protect_range_fault_fn(void *) {
  size_t page = qs_page_size();
  char *p = static_cast<char *>(
      mmap(nullptr, page, PROT_READ | PROT_WRITE,
           MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (p == MAP_FAILED) _exit(1);
  p[0] = 'x';
  qs_protect_range(p, page);
  p[0] = 'y';
  _exit(0);
}

static void test_protect_range() {
  test_start("protect-range");
  assert(expect_fault(protect_range_fault_fn, nullptr));
  test_ok();
}

// ===== 17. 大对象多页 underflow 越界 =====
static void multi_underflow_fault_fn(void *) {
  size_t page = qs_page_size();
  volatile char *p = static_cast<volatile char *>(
      qs_isolated_malloc_mode(page * 2, QS_MODE_UNDERFLOW));
  if (!p) _exit(1);
  p[-1] = 'x';
  _exit(0);
}

static void test_multi_underflow_fault() {
  test_start("multi-underflow-fault");
  assert(expect_fault(multi_underflow_fault_fn, nullptr));
  test_ok();
}

// ===== 18. 大对象多页 overflow 越界 =====
static void multi_overflow_mode_fault_fn(void *) {
  size_t page = qs_page_size();
  volatile char *p = static_cast<volatile char *>(
      qs_isolated_malloc_mode(page * 4, QS_MODE_OVERFLOW));
  if (!p) _exit(1);
  size_t obj_bytes = page * 4;
  p[obj_bytes] = 'x';
  _exit(0);
}

static void test_multi_overflow_mode_fault() {
  test_start("multi-overflow-mode-fault");
  assert(expect_fault(multi_overflow_mode_fault_fn, nullptr));
  test_ok();
}

int main() {
  fprintf(stderr, "=== QuickSafe Runtime 完整自测 ===\n");

  test_basic_alloc_free();
  test_ordinary_dispatch();
  test_null_free();
  test_single_page_ok();
  test_underflow_fault();
  test_overflow_fault();
  test_multi_page_ok();
  test_multi_page_overflow();
  test_uaf_fault();
  test_double_free();
  test_mixed_free();
  test_single_quarantine();
  test_multi_quarantine();
  test_concurrent();
  test_global();
  test_protect_range();
  test_multi_underflow_fault();
  test_multi_overflow_mode_fault();

  fprintf(stderr, "\n=== 结果: %d/%d 通过 ===\n", g_pass, g_count);
  if (g_pass == g_count) {
    fprintf(stderr, "RUNTIME_TEST_OK\n");
    return 0;
  }
  fprintf(stderr, "RUNTIME_TEST_FAIL\n");
  return 1;
}
