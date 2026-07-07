#include "qs_runtime.h"

#include <errno.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

namespace {

// ===== 常量 =====
constexpr size_t SINGLE_POOL_SIZE = 1ULL << 28; // 256 MB 单页池
constexpr size_t MULTI_POOL_SIZE  = 1ULL << 30; // 1 GB 多页池
// ===== 基本全局状态（trivially initialized） =====
size_t g_page_size = 0;
char *g_single_pool = nullptr;
size_t g_single_pool_size = 0;
size_t g_single_object_slots = 0;
char *g_multi_pool = nullptr;
size_t g_multi_pool_size = 0;
size_t g_multi_total_pages = 0;
int g_runtime_initialized = 0;
pthread_mutex_t g_init_mu = PTHREAD_MUTEX_INITIALIZER;
int g_runtime_log_enabled = -1;
qs_signal_reporter_t g_signal_reporter = nullptr;

extern "C" void *isolate_malloc(size_t size) __attribute__((weak));

// ===== C++ 容器（用指针，在 lazy init 中 new，避免静态初始化顺序问题） =====
std::mutex *g_mu = nullptr;

struct Allocation {
  void *user;
  char *page_base;
  size_t object_pages;
  size_t requested_size;
  size_t usable_size;
  int mode;
  bool single_page;
  bool is_global;
  bool freed;
  pthread_t owner;
  size_t buddy_start;
  size_t buddy_order;
};

struct MteAllocation {
  void *user;
  uintptr_t untagged_user;
  size_t requested_size;
  bool freed;
  pthread_t owner;
};

struct PtrHash {
  size_t operator()(const void *ptr) const {
    return reinterpret_cast<uintptr_t>(ptr) >> 4;
  }
};

std::unordered_map<void *, Allocation, PtrHash> *g_allocations = nullptr;
std::unordered_map<void *, MteAllocation, PtrHash> *g_mte_allocations = nullptr;
std::vector<size_t> *g_single_free_slots = nullptr;
std::deque<size_t> *g_multi_quarantine = nullptr;
size_t g_multi_quarantine_cap = 16;

// ===== 简单 PRNG =====
unsigned g_rng_state = 0x12345678u;
unsigned next_rand() {
  g_rng_state = g_rng_state * 1103515245u + 12345u;
  return (g_rng_state >> 16) & 0x7fffffffu;
}

// ===== Buddy Allocator =====
class BuddyAllocator {
  size_t total_pages_;
  size_t max_order_;
  std::vector<std::vector<size_t>> free_lists_;
  std::unordered_map<size_t, size_t> allocated_;
  bool initialized_;

public:
  BuddyAllocator() : total_pages_(0), max_order_(0), initialized_(false) {}

  void init(size_t pages) {
    total_pages_ = pages;
    max_order_ = 0;
    while ((1ULL << max_order_) < pages) max_order_++;
    free_lists_.clear();
    free_lists_.resize(max_order_ + 1);
    free_lists_[max_order_].push_back(0);
    allocated_.clear();
    initialized_ = true;
  }

  static size_t order_for(size_t n) {
    size_t k = 0;
    while ((1ULL << k) < n) k++;
    return k;
  }

  size_t alloc(size_t n) {
    if (!initialized_ || free_lists_.empty()) return SIZE_MAX;
    size_t need = order_for(n);
    size_t k = need;
    while (k <= max_order_ && free_lists_[k].empty()) k++;
    if (k > max_order_) return SIZE_MAX;
    size_t start = free_lists_[k].back();
    free_lists_[k].pop_back();
    while (k > need) {
      k--;
      size_t buddy = start + (1ULL << k);
      free_lists_[k].push_back(buddy);
    }
    allocated_[start] = need;
    return start;
  }

  void dealloc(size_t start) {
    if (!initialized_) return;
    auto it = allocated_.find(start);
    if (it == allocated_.end()) return;
    size_t order = it->second;
    allocated_.erase(it);
    while (order < max_order_) {
      size_t buddy = start ^ (1ULL << order);
      auto &fl = free_lists_[order];
      auto bit = std::find(fl.begin(), fl.end(), buddy);
      if (bit == fl.end()) break;
      fl.erase(bit);
      if (buddy < start) start = buddy;
      order++;
    }
    free_lists_[order].push_back(start);
  }
};

BuddyAllocator *g_buddy = nullptr;

// ===== 辅助函数 =====
size_t page_size_cached() {
  if (g_page_size == 0) {
    long value = sysconf(_SC_PAGESIZE);
    g_page_size = value > 0 ? static_cast<size_t>(value) : 4096;
  }
  return g_page_size;
}

size_t round_up_pages(size_t size) {
  size_t page = page_size_cached();
  if (size == 0) size = 1;
  return ((size + page - 1) / page) * page;
}

unsigned long current_thread_id() {
  return static_cast<unsigned long>(
      reinterpret_cast<uintptr_t>(pthread_self()));
}

bool runtime_log_enabled() {
  if (g_runtime_log_enabled < 0) {
    const char *env = getenv("QS_RUNTIME_LOG");
    g_runtime_log_enabled = (env == nullptr || strcmp(env, "0") != 0) ? 1 : 0;
  }
  return g_runtime_log_enabled != 0;
}

void runtime_log(const char *event, const char *detail, void *ptr,
                 size_t requested, size_t usable) {
  if (!runtime_log_enabled()) return;
  fprintf(stderr,
          "[runtime][tid=%lu] %s %s ptr=%p requested=%zu usable=%zu\n",
          current_thread_id(), event, detail, ptr, requested, usable);
  fflush(stderr);
}

uintptr_t untag_pointer(const void *ptr) {
  return reinterpret_cast<uintptr_t>(ptr) & 0x00ffffffffffffffULL;
}

// ===== 错误报告（定义见下方，此处前置声明供 segv_handler 使用） =====
void print_error_report(const char *error_type, void *fault_addr,
                        const Allocation *alloc,
                        const MteAllocation *mte_alloc, bool is_signal);
const Allocation *classify_fault(void *fault_addr, const char **error_type);
const MteAllocation *classify_mte_fault(void *fault_addr);

void segv_handler(int sig, siginfo_t *info, void *) {
  // 保留原有单行日志（verify.sh 依赖 grep "signal=SIGSEGV"）
  char line[256];
  int len = snprintf(line, sizeof(line),
                     "[runtime][tid=%lu] signal=SIGSEGV addr=%p code=%d\n",
                     current_thread_id(), info ? info->si_addr : 0, sig);
  write(STDERR_FILENO, line, len);

  // ASan 风格错误报告
  void *fault = info ? info->si_addr : nullptr;
  const char *error_type = "unknown-memory-access";
  const Allocation *alloc = classify_fault(fault, &error_type);
  const MteAllocation *mte_alloc = classify_mte_fault(fault);
  if (mte_alloc != nullptr) {
    error_type = mte_alloc->freed ? "mte-use-after-free"
                                  : "mte-tag-check-fault";
  }
  print_error_report(error_type, fault, alloc, mte_alloc, /*is_signal=*/true);
  if (g_signal_reporter != nullptr) {
    g_signal_reporter(sig, fault);
  }

  _Exit(111);
}

// 打印 QuickSafe 元数据错误报告
// 在信号上下文调用时，is_signal=true，用 write 输出
// 在普通上下文调用时，is_signal=false，用 fprintf 输出
void print_error_report(const char *error_type, void *fault_addr,
                        const Allocation *alloc,
                        const MteAllocation *mte_alloc, bool is_signal) {
  char header[256];
  int hlen = snprintf(header, sizeof(header),
                      "\n"
                      "========================================================"
                      "=========================\n"
                      "==PID=%d==ERROR: QuickSafe: %s on address %p\n",
                      getpid(), error_type, fault_addr);
  if (is_signal) {
    write(STDERR_FILENO, header, hlen);
  } else {
    fputs(header, stderr);
  }

  if (alloc) {
    char ctx[512];
    size_t page = page_size_cached();
    const char *mode_str =
        alloc->mode == QS_MODE_OVERFLOW ? "overflow" : "underflow";
    const char *kind_str = alloc->single_page ? "single-page" : "multi-page";
    int clen = snprintf(
        ctx, sizeof(ctx),
        "  Isolated region: [%p, %p)  mode=%s  kind=%s  size=%zu\n",
        static_cast<void *>(alloc->page_base),
        static_cast<void *>(alloc->page_base + alloc->object_pages * page),
        mode_str, kind_str, alloc->requested_size);
    if (is_signal) {
      write(STDERR_FILENO, ctx, clen);
    } else {
      fputs(ctx, stderr);
    }

    // guard page 位置
    char guard[256];
    int glen = snprintf(
        guard, sizeof(guard),
        "  Guard pages: left=[%p, %p)  right=[%p, %p)  (PROT_NONE)\n",
        static_cast<void *>(alloc->page_base - page),
        static_cast<void *>(alloc->page_base),
        static_cast<void *>(alloc->page_base + alloc->object_pages * page),
        static_cast<void *>(alloc->page_base +
                            (alloc->object_pages + 1) * page));
    if (is_signal) {
      write(STDERR_FILENO, guard, glen);
    } else {
      fputs(guard, stderr);
    }
  }
  if (mte_alloc) {
    char mte[512];
    int mlen = snprintf(
        mte, sizeof(mte),
        "  MTE allocation: tagged=%p untagged=%p size=%zu freed=%s owner=%lu\n",
        mte_alloc->user, reinterpret_cast<void *>(mte_alloc->untagged_user),
        mte_alloc->requested_size, mte_alloc->freed ? "true" : "false",
        static_cast<unsigned long>(
            reinterpret_cast<uintptr_t>(mte_alloc->owner)));
    if (is_signal) {
      write(STDERR_FILENO, mte, mlen);
    } else {
      fputs(mte, stderr);
    }
  }

  char footer[128];
  int flen = snprintf(footer, sizeof(footer),
                      "==PID=%d==ABORTING\n"
                      "========================================================"
                      "=========================\n",
                      getpid());
  if (is_signal) {
    write(STDERR_FILENO, footer, flen);
  } else {
    fputs(footer, stderr);
  }
  fflush(stderr);
}

// 根据故障地址判定错误类型并查找关联的 Allocation
// 在信号上下文中调用，需 async-signal-safe
const Allocation *classify_fault(void *fault_addr, const char **error_type) {
  *error_type = "unknown-memory-access";
  if (!g_allocations) return nullptr;

  uintptr_t addr = reinterpret_cast<uintptr_t>(fault_addr);
  size_t page = g_page_size;

  for (auto &kv : *g_allocations) {
    const Allocation &a = kv.second;
    uintptr_t obj_start =
        reinterpret_cast<uintptr_t>(a.page_base);
    uintptr_t obj_end = obj_start + a.object_pages * page;
    uintptr_t left_guard_start = obj_start - page;
    uintptr_t left_guard_end = obj_start;
    uintptr_t right_guard_start = obj_end;
    uintptr_t right_guard_end = obj_end + page;

    if (a.freed && addr >= obj_start && addr < obj_end) {
      *error_type = "use-after-free";
      return &a;
    }
    if (!a.freed && addr >= left_guard_start && addr < left_guard_end) {
      *error_type = a.is_global ? "global-buffer-overflow"
                                : "heap-buffer-overflow";
      return &a;
    }
    if (!a.freed && addr >= right_guard_start && addr < right_guard_end) {
      *error_type = a.is_global ? "global-buffer-overflow"
                                : "heap-buffer-overflow";
      return &a;
    }
  }
  return nullptr;
}

const MteAllocation *classify_mte_fault(void *fault_addr) {
  if (!g_mte_allocations || fault_addr == nullptr) return nullptr;
  uintptr_t fault = untag_pointer(fault_addr);
  const MteAllocation *fallback = nullptr;
  for (auto &kv : *g_mte_allocations) {
    const MteAllocation &allocation = kv.second;
    uintptr_t start = allocation.untagged_user;
    uintptr_t end = start + allocation.requested_size;
    if (fault >= start && fault < end) {
      return &allocation;
    }
    if (fault >= start && fault < end + page_size_cached()) {
      fallback = &allocation;
    }
  }
  return fallback;
}

// ===== 内存布局打印：分类输出各段范围 =====
void print_memory_layout() {
  if (!runtime_log_enabled()) return;
  fprintf(stderr, "[runtime][tid=%lu] ===== 内存布局摘要 =====\n",
          current_thread_id());

  // 隔离区范围（来自运行时池，已知地址）
  if (g_single_pool) {
    fprintf(stderr,
            "[runtime] 隔离区-单页池 范围=[%p, %p) 大小=%zu\n",
            static_cast<void *>(g_single_pool),
            static_cast<void *>(g_single_pool + g_single_pool_size),
            g_single_pool_size);
  }
  if (g_multi_pool) {
    fprintf(stderr,
            "[runtime] 隔离区-多页池 范围=[%p, %p) 大小=%zu\n",
            static_cast<void *>(g_multi_pool),
            static_cast<void *>(g_multi_pool + g_multi_pool_size),
            g_multi_pool_size);
  }

  // 解析 /proc/self/maps，按地址/名称分类各段
  FILE *maps = fopen("/proc/self/maps", "r");
  if (!maps) {
    fprintf(stderr, "[runtime] 无法读取 /proc/self/maps\n");
    fflush(stderr);
    return;
  }

  unsigned long single_start =
      reinterpret_cast<unsigned long>(g_single_pool);
  unsigned long single_end = single_start + g_single_pool_size;
  unsigned long multi_start = reinterpret_cast<unsigned long>(g_multi_pool);
  unsigned long multi_end = multi_start + g_multi_pool_size;

  char line[512];
  while (fgets(line, sizeof(line), maps)) {
    unsigned long start = 0, end = 0;
    char perms[8] = "";
    char path[256] = "";
    int got = sscanf(line, "%lx-%lx %7s %*s %*s %*s %255[^\n]", &start, &end,
                     perms, path);
    if (got < 3) continue;

    // 去掉路径前导空白
    char *p = path;
    while (*p == ' ' || *p == '\t') p++;

    const char *category = "其他";
    if (strstr(p, "[stack]")) {
      category = "栈(stack)";
    } else if (strstr(p, "[heap]")) {
      category = "堆(heap)";
    } else if (strstr(p, "[vdso]")) {
      category = "vdso";
    } else if (strstr(p, "[vvar]")) {
      category = "vvar";
    } else if (g_single_pool && start >= single_start && start < single_end) {
      category = "隔离区-单页池";
    } else if (g_multi_pool && start >= multi_start && start < multi_end) {
      category = "隔离区-多页池";
    } else if (p[0] == '\0') {
      category = "匿名映射";
    } else {
      category = "文件映射";
    }

    fprintf(stderr,
            "[runtime] 段=%-16s 范围=[%p, %p) 大小=%-10zu perms=%s 路径=%s\n",
            category, reinterpret_cast<void *>(start),
            reinterpret_cast<void *>(end), static_cast<size_t>(end - start),
            perms, p);
  }
  fclose(maps);
  fprintf(stderr, "[runtime] ===== 内存布局结束 =====\n");
  fflush(stderr);
}

// ===== Lazy 初始化（避免 C++ 静态初始化顺序问题） =====
void ensure_runtime_init() {
  if (g_runtime_initialized) return;
  pthread_mutex_lock(&g_init_mu);
  if (!g_runtime_initialized) {
    g_mu = new std::mutex();
    g_allocations = new std::unordered_map<void *, Allocation, PtrHash>();
    g_mte_allocations =
        new std::unordered_map<void *, MteAllocation, PtrHash>();
    g_single_free_slots = new std::vector<size_t>();
    g_multi_quarantine = new std::deque<size_t>();
    g_buddy = new BuddyAllocator();

    size_t page = page_size_cached();

    // 单页池：weaving layout
    size_t single_pages = SINGLE_POOL_SIZE / page;
    g_single_object_slots = single_pages / 2;
    g_single_pool = static_cast<char *>(
        mmap(nullptr, SINGLE_POOL_SIZE, PROT_NONE,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (g_single_pool == MAP_FAILED) {
      g_single_pool = nullptr;
      runtime_log("init-fail", "single-pool-mmap", nullptr, SINGLE_POOL_SIZE, 0);
    } else {
      g_single_pool_size = SINGLE_POOL_SIZE;
      g_single_free_slots->reserve(g_single_object_slots);
      for (size_t i = 0; i < g_single_object_slots; ++i) {
        g_single_free_slots->push_back(i);
      }
    }

    // 多页池：buddy allocator
    size_t multi_pages = MULTI_POOL_SIZE / page;
    size_t buddy_pages = 1;
    while (buddy_pages < multi_pages) buddy_pages <<= 1;
    g_multi_total_pages = buddy_pages;
    g_multi_pool = static_cast<char *>(
        mmap(nullptr, buddy_pages * page, PROT_NONE,
             MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
    if (g_multi_pool == MAP_FAILED) {
      g_multi_pool = nullptr;
      runtime_log("init-fail", "multi-pool-mmap", nullptr, buddy_pages * page, 0);
    } else {
      g_multi_pool_size = buddy_pages * page;
      g_buddy->init(buddy_pages);
    }

    // 默认模式：underflow（页首）。对象放置模式由 JSON 配置按对象指定，
    // 经 pass 调用 qs_isolated_malloc_mode 传入，不再支持环境变量全局配置。

    if (g_single_pool) {
      runtime_log("init", "single-pool", g_single_pool, g_single_pool_size,
                  g_single_object_slots);
    }
    if (g_multi_pool) {
      runtime_log("init", "multi-pool", g_multi_pool, g_multi_pool_size,
                  g_multi_total_pages);
    }

    // 打印程序内存布局：栈、堆、隔离区、代码段/数据段等
    print_memory_layout();

    g_runtime_initialized = 1;
  }
  pthread_mutex_unlock(&g_init_mu);
}

// ===== 单页分配 =====
void *single_page_alloc(size_t size, int mode, bool is_global) {
  size_t page = page_size_cached();
  std::lock_guard<std::mutex> lock(*g_mu);

  if (!g_single_pool || g_single_free_slots->empty()) {
    runtime_log("alloc-fail", "single-pool-full", nullptr, size, page);
    return nullptr;
  }

  size_t idx = next_rand() % g_single_free_slots->size();
  size_t slot = (*g_single_free_slots)[idx];
  (*g_single_free_slots)[idx] = g_single_free_slots->back();
  g_single_free_slots->pop_back();

  char *object_page = g_single_pool + slot * 2 * page;

  if (mprotect(object_page, page, PROT_READ | PROT_WRITE) != 0) {
    runtime_log("alloc-fail", "single-mprotect", object_page, size, page);
    g_single_free_slots->push_back(slot);
    return nullptr;
  }

  char *user;
  if (mode == QS_MODE_OVERFLOW) {
    user = object_page + page - size;
  } else {
    user = object_page;
  }

  Allocation alloc{};
  alloc.user = user;
  alloc.page_base = object_page;
  alloc.object_pages = 1;
  alloc.requested_size = size;
  alloc.usable_size = page;
  alloc.mode = mode;
  alloc.single_page = true;
  alloc.is_global = is_global;
  alloc.freed = false;
  alloc.owner = pthread_self();
  alloc.buddy_start = 0;
  alloc.buddy_order = 0;
  (*g_allocations)[user] = alloc;

  runtime_log("alloc", is_global ? "isolated-global" : "isolated", user, size,
              page);
  return user;
}

// ===== 多页分配 =====
void *multi_page_alloc(size_t size, int mode, bool is_global) {
  size_t page = page_size_cached();
  size_t obj_pages = round_up_pages(size) / page;
  size_t total_needed = obj_pages + 2;

  std::lock_guard<std::mutex> lock(*g_mu);

  size_t start = g_buddy->alloc(total_needed);
  if (start == SIZE_MAX) {
    runtime_log("alloc-fail", "multi-pool-full", nullptr, size,
                obj_pages * page);
    return nullptr;
  }

  char *block_base = g_multi_pool + start * page;
  char *object_base = block_base + page;

  if (mprotect(object_base, obj_pages * page, PROT_READ | PROT_WRITE) != 0) {
    runtime_log("alloc-fail", "multi-mprotect", object_base, size,
                obj_pages * page);
    g_buddy->dealloc(start);
    return nullptr;
  }

  char *user;
  if (mode == QS_MODE_OVERFLOW) {
    user = object_base + obj_pages * page - size;
  } else {
    user = object_base;
  }

  Allocation alloc{};
  alloc.user = user;
  alloc.page_base = object_base;
  alloc.object_pages = obj_pages;
  alloc.requested_size = size;
  alloc.usable_size = obj_pages * page;
  alloc.mode = mode;
  alloc.single_page = false;
  alloc.is_global = is_global;
  alloc.freed = false;
  alloc.owner = pthread_self();
  alloc.buddy_start = start;
  alloc.buddy_order = BuddyAllocator::order_for(total_needed);
  (*g_allocations)[user] = alloc;

  runtime_log("alloc", is_global ? "isolated-global-multi" : "isolated-multi",
              user, size, obj_pages * page);
  return user;
}

} // namespace

// ===== 公开 API =====

extern "C" size_t qs_page_size(void) {
  return page_size_cached();
}

extern "C" void qs_install_segv_handler(void) {
  struct sigaction action;
  memset(&action, 0, sizeof(action));
  action.sa_sigaction = segv_handler;
  action.sa_flags = SA_SIGINFO;
  sigemptyset(&action.sa_mask);
  sigaction(SIGSEGV, &action, nullptr);
}

__attribute__((constructor)) static void qs_runtime_init(void) {
  qs_install_segv_handler();
}

extern "C" int qs_in_guard_region(const void *ptr) {
  const char *p = static_cast<const char *>(ptr);
  if (g_single_pool && p >= g_single_pool &&
      p < g_single_pool + g_single_pool_size) {
    return 1;
  }
  if (g_multi_pool && p >= g_multi_pool &&
      p < g_multi_pool + g_multi_pool_size) {
    return 1;
  }
  return 0;
}

extern "C" int qs_protect_range(void *addr, size_t size) {
  if (!addr || size == 0) return -1;
  size_t page = page_size_cached();
  uintptr_t start = reinterpret_cast<uintptr_t>(addr);
  uintptr_t aligned_start = start & ~(static_cast<uintptr_t>(page) - 1);
  uintptr_t end = start + size;
  uintptr_t aligned_end =
      (end + page - 1) & ~(static_cast<uintptr_t>(page) - 1);
  size_t prot_size = static_cast<size_t>(aligned_end - aligned_start);
  return mprotect(reinterpret_cast<void *>(aligned_start), prot_size,
                  PROT_NONE);
}

extern "C" void *qs_isolated_malloc_mode(size_t size, int mode) {
  ensure_runtime_init();
  if (size == 0) size = 1;
  size_t page = page_size_cached();
  if (size <= page) {
    return single_page_alloc(size, mode, false);
  }
  return multi_page_alloc(size, mode, false);
}

extern "C" void *guard_malloc(size_t size, int mode) {
  return qs_isolated_malloc_mode(size, mode);
}

extern "C" void *qs_isolated_malloc(size_t size) {
  ensure_runtime_init();
  return qs_isolated_malloc_mode(size, QS_MODE_UNDERFLOW);
}

extern "C" void *qs_isolated_global(size_t size) {
  ensure_runtime_init();
  if (size == 0) size = 1;
  size_t page = page_size_cached();
  if (size <= page) {
    return single_page_alloc(size, QS_MODE_UNDERFLOW, true);
  }
  return multi_page_alloc(size, QS_MODE_UNDERFLOW, true);
}

extern "C" void qs_set_multi_quarantine_capacity(size_t cap) {
  ensure_runtime_init();
  std::lock_guard<std::mutex> lock(*g_mu);
  g_multi_quarantine_cap = cap;
}

extern "C" int qs_is_isolated(void *ptr) {
  if (ptr == nullptr) return 0;
  ensure_runtime_init();
  std::lock_guard<std::mutex> lock(*g_mu);
  return g_allocations->find(ptr) != g_allocations->end() ? 1 : 0;
}

extern "C" void qs_isolated_free(void *ptr) {
  if (ptr == nullptr) {
    runtime_log("free", "isolated-null", ptr, 0, 0);
    return;
  }
  ensure_runtime_init();

  size_t page = page_size_cached();
  Allocation allocation{};

  {
    std::lock_guard<std::mutex> lock(*g_mu);
    auto it = g_allocations->find(ptr);
    if (it == g_allocations->end()) {
      runtime_log("free-error", "not-isolated", ptr, 0, 0);
      print_error_report("attempting-to-free-non-isolated", ptr, nullptr,
                         nullptr, /*is_signal=*/false);
      return;
    }
    if (it->second.freed) {
      runtime_log("free-error", "double-free", ptr,
                  it->second.requested_size, it->second.usable_size);
      print_error_report("double-free", ptr, &it->second, nullptr,
                         /*is_signal=*/false);
      return;
    }
    it->second.freed = true;
    allocation = it->second;

    if (mprotect(allocation.page_base, allocation.object_pages * page,
                 PROT_NONE) != 0) {
      runtime_log("free-error", "mprotect-freed", ptr,
                  allocation.requested_size, allocation.usable_size);
    }

    if (allocation.single_page) {
      size_t slot =
          static_cast<size_t>(allocation.page_base - g_single_pool) /
          (2 * page);
      g_single_free_slots->push_back(slot);
    } else {
      g_multi_quarantine->push_back(allocation.buddy_start);
      while (g_multi_quarantine->size() > g_multi_quarantine_cap) {
        size_t old_start = g_multi_quarantine->front();
        g_multi_quarantine->pop_front();
        g_buddy->dealloc(old_start);
      }
    }
  }

  runtime_log("free", "isolated-protected", ptr, allocation.requested_size,
              allocation.usable_size);
}

extern "C" void guard_free(void *ptr) {
  qs_isolated_free(ptr);
}

extern "C" void qs_free(void *ptr) {
  if (ptr == nullptr) {
    runtime_log("free", "null", ptr, 0, 0);
    return;
  }
  ensure_runtime_init();
  if (qs_in_guard_region(ptr)) {
    qs_isolated_free(ptr);
    return;
  }
  {
    std::lock_guard<std::mutex> lock(*g_mu);
    auto it = g_mte_allocations->find(ptr);
    if (it != g_mte_allocations->end()) {
      it->second.freed = true;
      runtime_log("free", "mte-isolate", ptr, it->second.requested_size, 0);
      free(ptr);
      return;
    }
  }
  runtime_log("free", "ordinary", ptr, 0, 0);
  free(ptr);
}

extern "C" void *qs_realloc(void *ptr, size_t size) {
  if (ptr == nullptr) {
    runtime_log("realloc", "null-ordinary", ptr, size, 0);
    return realloc(nullptr, size);
  }

  if (size == 0) {
    runtime_log("realloc", "size-zero-free", ptr, 0, 0);
    qs_free(ptr);
    return nullptr;
  }

  ensure_runtime_init();
  if (!qs_in_guard_region(ptr)) {
    runtime_log("realloc", "ordinary", ptr, size, 0);
    return realloc(ptr, size);
  }

  Allocation old{};
  {
    std::lock_guard<std::mutex> lock(*g_mu);
    auto it = g_allocations->find(ptr);
    if (it == g_allocations->end()) {
      runtime_log("realloc-error", "guard-region-not-isolated", ptr, size, 0);
      print_error_report("attempting-to-realloc-non-isolated", ptr, nullptr,
                         nullptr, /*is_signal=*/false);
      return nullptr;
    }
    if (it->second.freed) {
      runtime_log("realloc-error", "use-after-free", ptr,
                  it->second.requested_size, size);
      print_error_report("realloc-after-free", ptr, &it->second, nullptr,
                         /*is_signal=*/false);
      return nullptr;
    }
    old = it->second;
  }

  void *replacement = qs_isolated_malloc_mode(size, old.mode);
  if (!replacement) {
    runtime_log("realloc-error", "isolated-alloc-failed", ptr, size,
                old.requested_size);
    return nullptr;
  }

  size_t copy_size = std::min(old.requested_size, size);
  memcpy(replacement, ptr, copy_size);
  qs_isolated_free(ptr);
  runtime_log("realloc", "isolated-moved", replacement, size, old.requested_size);
  return replacement;
}

extern "C" void qs_set_runtime_log_enabled(int enabled) {
  g_runtime_log_enabled = enabled ? 1 : 0;
}

extern "C" void qs_set_signal_reporter(qs_signal_reporter_t reporter) {
  g_signal_reporter = reporter;
}

extern "C" void *qs_mte_malloc(size_t size) {
  ensure_runtime_init();
  if (size == 0) size = 1;
  if (isolate_malloc == nullptr) {
    runtime_log("alloc-fail", "mte-isolate-missing-symbol", nullptr, size, 0);
    return nullptr;
  }
  void *ptr = isolate_malloc(size);
  if (ptr == nullptr) {
    runtime_log("alloc-fail", "mte-isolate", nullptr, size, 0);
    return nullptr;
  }
  {
    std::lock_guard<std::mutex> lock(*g_mu);
    MteAllocation allocation{};
    allocation.user = ptr;
    allocation.untagged_user = untag_pointer(ptr);
    allocation.requested_size = size;
    allocation.freed = false;
    allocation.owner = pthread_self();
    (*g_mte_allocations)[ptr] = allocation;
  }
  runtime_log("alloc", "mte-isolate", ptr, size, 0);
  return ptr;
}

extern "C" void qs_mte_free(void *ptr) {
  if (ptr == nullptr) {
    runtime_log("free", "mte-null", ptr, 0, 0);
    return;
  }
  ensure_runtime_init();
  {
    std::lock_guard<std::mutex> lock(*g_mu);
    auto it = g_mte_allocations->find(ptr);
    if (it != g_mte_allocations->end()) {
      it->second.freed = true;
      runtime_log("free", "mte-isolate", ptr, it->second.requested_size, 0);
    } else {
      runtime_log("free", "mte-untracked", ptr, 0, 0);
    }
  }
  free(ptr);
}
