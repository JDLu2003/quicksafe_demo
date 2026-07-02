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
#include <execinfo.h>
#include <sys/wait.h>
#include <fcntl.h>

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
constexpr int QS_MAX_TRACE = 16;                 // 分配栈最大帧数

// 主可执行文件的加载基址（PIE 偏移修正用），在 ensure_runtime_init 中计算
uintptr_t g_exe_base = 0;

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
  void *alloc_trace[QS_MAX_TRACE]; // 分配时栈帧
  int alloc_trace_size;            // 实际帧数
};

struct PtrHash {
  size_t operator()(const void *ptr) const {
    return reinterpret_cast<uintptr_t>(ptr) >> 4;
  }
};

std::unordered_map<void *, Allocation, PtrHash> *g_allocations = nullptr;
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

void runtime_log(const char *event, const char *detail, void *ptr,
                 size_t requested, size_t usable) {
  fprintf(stderr,
          "[runtime][tid=%lu] %s %s ptr=%p requested=%zu usable=%zu\n",
          current_thread_id(), event, detail, ptr, requested, usable);
  fflush(stderr);
}

// ===== ASan 风格错误报告（定义见下方，此处前置声明供 segv_handler 使用） =====
void print_error_report(const char *error_type, void *fault_addr,
                        const Allocation *alloc, bool is_signal);
const Allocation *classify_fault(void *fault_addr, const char **error_type);

// 主可执行文件路径（在 ensure_runtime_init 中解析，供 addr2line 使用）
char g_exe_path[256] = "";

// 读取 /proc/self/maps，找到主可执行文件的最低映射地址作为 PIE 加载基址
uintptr_t get_exe_base() {
  // 先解析 /proc/self/exe 的真实路径（fork 子进程中 /proc/self/exe 会指向 addr2line）
  ssize_t len = readlink("/proc/self/exe", g_exe_path, sizeof(g_exe_path) - 1);
  if (len > 0) g_exe_path[len] = '\0';

  FILE *maps = fopen("/proc/self/maps", "r");
  if (!maps) return 0;
  char line[512];

  uintptr_t base = 0;
  while (fgets(line, sizeof(line), maps)) {
    unsigned long start = 0;
    char path[256] = "";
    sscanf(line, "%lx-%*x %*s %*s %*s %*s %255[^\n]", &start, path);
    char *p = path;
    while (*p == ' ' || *p == '\t') p++;
    if (g_exe_path[0] && strcmp(p, g_exe_path) == 0) {
      base = static_cast<uintptr_t>(start);
      break;
    }
  }
  fclose(maps);
  return base;
}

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
  print_error_report(error_type, fault, alloc, /*is_signal=*/true);

  _Exit(111);
}

// ===== ASan 风格错误报告 =====
// 通过 fork 子进程调用 addr2line，把地址翻译成 函数+文件:行号
// 在信号上下文中使用 write/fork/_exit 等 async-signal-safe 接口
void resolve_trace(void *const *frames, int n, FILE *out) {
  if (n <= 0) return;
  // 构造 addr2line 参数：addr2line -e <exe_path> -f -C -i addr0 addr1 ...
  std::vector<std::string> args;
  args.push_back("addr2line");
  args.push_back("-e");
  args.push_back(g_exe_path[0] ? g_exe_path : "/proc/self/exe");
  args.push_back("-f");
  args.push_back("-C");
  args.push_back("-i");
  char addr_buf[32];
  for (int i = 0; i < n; ++i) {
    // PIE 偏移修正：减去加载基址，得到 ELF 内的相对地址
    uintptr_t rel = reinterpret_cast<uintptr_t>(frames[i]) - g_exe_base;
    snprintf(addr_buf, sizeof(addr_buf), "0x%lx",
             static_cast<unsigned long>(rel));
    args.push_back(addr_buf);
  }

  int pipefd[2];
  if (pipe(pipefd) != 0) {
    // 管道失败：仅打印原始地址
    for (int i = 0; i < n; ++i) {
      fprintf(out, "    #%d %p\n", i, frames[i]);
    }
    return;
  }

  pid_t pid = fork();
  if (pid == 0) {
    // 子进程
    close(pipefd[0]);
    dup2(pipefd[1], STDOUT_FILENO);
    close(pipefd[1]);
    std::vector<char *> argv;
    for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    execvp("addr2line", argv.data());
    // execvp 失败：输出占位
    _Exit(127);
  }
  close(pipefd[1]);

  // 主进程读子进程输出
  std::string output;
  char buf[4096];
  ssize_t rd;
  while ((rd = read(pipefd[0], buf, sizeof(buf))) > 0) {
    output.append(buf, rd);
  }
  close(pipefd[0]);
  int status = 0;
  waitpid(pid, &status, 0);

  // addr2line -f -C -i 对每个地址输出两行：函数名、文件:行号
  // 解析输出，按帧打印
  std::vector<std::string> lines;
  {
    std::string cur;
    for (char c : output) {
      if (c == '\n') {
        lines.push_back(cur);
        cur.clear();
      } else {
        cur.push_back(c);
      }
    }
    if (!cur.empty()) lines.push_back(cur);
  }

  for (int i = 0; i < n; ++i) {
    std::string func = "?";
    std::string loc = "?";
    if ((int)lines.size() >= (i + 1) * 2) {
      func = lines[i * 2];
      loc = lines[i * 2 + 1];
    }
    // 跳过运行时内部帧（qs_runtime.cpp / backtrace 相关）
    fprintf(out, "    #%d %p in %s %s\n", i, frames[i], func.c_str(),
            loc.c_str());
  }
}

// 信号安全版本的栈解析：用 write 输出，不用 fprintf
void resolve_trace_signal(void *const *frames, int n) {
  if (n <= 0) return;
  // 信号上下文安全版：fork 子进程调 addr2line，子进程将 stdout 重定向到 stderr
  pid_t pid = fork();
  if (pid == 0) {
    // 子进程：将 stdout 重定向到 stderr，使 addr2line 输出与错误报告一同出现
    dup2(STDERR_FILENO, STDOUT_FILENO);
    std::vector<std::string> args;
    args.push_back("addr2line");
    args.push_back("-e");
    args.push_back(g_exe_path[0] ? g_exe_path : "/proc/self/exe");
    args.push_back("-f");
    args.push_back("-C");
    args.push_back("-i");
    char addr_buf[32];
    for (int i = 0; i < n; ++i) {
      uintptr_t rel = reinterpret_cast<uintptr_t>(frames[i]) - g_exe_base;
      snprintf(addr_buf, sizeof(addr_buf), "0x%lx",
               static_cast<unsigned long>(rel));
      args.push_back(addr_buf);
    }
    std::vector<char *> argv;
    for (auto &a : args) argv.push_back(const_cast<char *>(a.c_str()));
    argv.push_back(nullptr);
    execvp("addr2line", argv.data());
    _Exit(127);
  }
  int status = 0;
  waitpid(pid, &status, 0);
}

// 打印 ASan 风格错误报告
// 在信号上下文调用时，is_signal=true，用 write 输出
// 在普通上下文调用时，is_signal=false，用 fprintf 输出
void print_error_report(const char *error_type, void *fault_addr,
                        const Allocation *alloc, bool is_signal) {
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

  // 当前访问栈
  void *frames[QS_MAX_TRACE];
  int n = backtrace(frames, QS_MAX_TRACE);
  // 跳过前 2 帧（print_error_report 本身 + backtrace）
  int skip = 2;
  if (n > skip) {
    const char *access_hdr =
        "  Access by thread T0:\n";
    if (is_signal) {
      write(STDERR_FILENO, access_hdr, strlen(access_hdr));
      resolve_trace_signal(frames + skip, n - skip);
    } else {
      fputs(access_hdr, stderr);
      resolve_trace(frames + skip, n - skip, stderr);
    }
  }

  // 分配栈（若有关联的 Allocation）
  if (alloc && alloc->alloc_trace_size > 0) {
    const char *alloc_hdr = "  Object allocated here:\n";
    if (is_signal) {
      write(STDERR_FILENO, alloc_hdr, strlen(alloc_hdr));
      resolve_trace_signal(alloc->alloc_trace, alloc->alloc_trace_size);
    } else {
      fputs(alloc_hdr, stderr);
      resolve_trace(alloc->alloc_trace, alloc->alloc_trace_size, stderr);
    }
  }

  // 上下文信息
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

// ===== 内存布局打印：分类输出各段范围 =====
void print_memory_layout() {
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
    g_single_free_slots = new std::vector<size_t>();
    g_multi_quarantine = new std::deque<size_t>();
    g_buddy = new BuddyAllocator();

    size_t page = page_size_cached();

    // 计算主可执行文件的 PIE 加载基址（供 addr2line 偏移修正）
    g_exe_base = get_exe_base();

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
  alloc.alloc_trace_size =
      backtrace(alloc.alloc_trace, QS_MAX_TRACE);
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
  alloc.alloc_trace_size =
      backtrace(alloc.alloc_trace, QS_MAX_TRACE);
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
                         /*is_signal=*/false);
      return;
    }
    if (it->second.freed) {
      runtime_log("free-error", "double-free", ptr,
                  it->second.requested_size, it->second.usable_size);
      print_error_report("double-free", ptr, &it->second,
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
                         /*is_signal=*/false);
      return nullptr;
    }
    if (it->second.freed) {
      runtime_log("realloc-error", "use-after-free", ptr,
                  it->second.requested_size, size);
      print_error_report("realloc-after-free", ptr, &it->second,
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
