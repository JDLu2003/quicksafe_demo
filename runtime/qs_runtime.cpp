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

#include <mutex>
#include <unordered_map>

namespace {

struct Allocation {
  void *mapping;
  void *object_page;
  size_t mapping_size;
  size_t requested_size;
  size_t usable_size;
  pthread_t owner;
  bool freed;
};

std::mutex g_mu;
std::unordered_map<void *, Allocation> g_allocations;
size_t g_page_size = 0;

size_t page_size_cached() {
  if (g_page_size == 0) {
    long value = sysconf(_SC_PAGESIZE);
    g_page_size = value > 0 ? static_cast<size_t>(value) : 4096;
  }
  return g_page_size;
}

size_t round_up_pages(size_t size) {
  size_t page = page_size_cached();
  if (size == 0) {
    size = 1;
  }
  return ((size + page - 1) / page) * page;
}

void runtime_log(const char *event, const char *detail, void *ptr,
                 size_t requested, size_t usable) {
  fprintf(stderr,
          "[runtime][tid=%lu] %s %s ptr=%p requested=%zu usable=%zu\n",
          static_cast<unsigned long>(pthread_self()), event, detail, ptr,
          requested, usable);
  fflush(stderr);
}

void segv_handler(int sig, siginfo_t *info, void *) {
  fprintf(stderr, "[runtime][tid=%lu] signal=SIGSEGV addr=%p code=%d\n",
          static_cast<unsigned long>(pthread_self()), info ? info->si_addr : 0,
          sig);
  fflush(stderr);
  _Exit(111);
}

} // namespace

extern "C" size_t qs_page_size(void) { return page_size_cached(); }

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

extern "C" void *qs_isolated_malloc(size_t size) {
  size_t usable = round_up_pages(size);
  size_t page = page_size_cached();
  size_t mapping_size = usable + 2 * page;

  void *mapping =
      mmap(nullptr, mapping_size, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (mapping == MAP_FAILED) {
    runtime_log("alloc-fail", strerror(errno), nullptr, size, usable);
    return nullptr;
  }

  char *object_page = static_cast<char *>(mapping) + page;
  char *user = object_page + usable - (size == 0 ? 1 : size);
  if (mprotect(object_page, usable, PROT_READ | PROT_WRITE) != 0) {
    runtime_log("alloc-fail", "mprotect-object", object_page, size, usable);
    munmap(mapping, mapping_size);
    return nullptr;
  }

  {
    std::lock_guard<std::mutex> lock(g_mu);
    g_allocations[user] = Allocation{mapping, object_page, mapping_size, size,
                                     usable, pthread_self(), false};
  }

  runtime_log("alloc", "isolated", user, size, usable);
  return user;
}

extern "C" int qs_is_isolated(void *ptr) {
  if (ptr == nullptr) {
    return 0;
  }
  std::lock_guard<std::mutex> lock(g_mu);
  return g_allocations.find(ptr) != g_allocations.end() ? 1 : 0;
}

extern "C" void qs_isolated_free(void *ptr) {
  if (ptr == nullptr) {
    runtime_log("free", "isolated-null", ptr, 0, 0);
    return;
  }

  Allocation allocation{};
  {
    std::lock_guard<std::mutex> lock(g_mu);
    auto it = g_allocations.find(ptr);
    if (it == g_allocations.end()) {
      runtime_log("free-error", "not-isolated", ptr, 0, 0);
      return;
    }
    if (it->second.freed) {
      runtime_log("free-error", "double-free", ptr, it->second.requested_size,
                  it->second.usable_size);
      return;
    }
    it->second.freed = true;
    allocation = it->second;
  }

  if (mprotect(allocation.object_page, allocation.usable_size, PROT_NONE) !=
      0) {
    runtime_log("free-error", "mprotect-freed", ptr, allocation.requested_size,
                allocation.usable_size);
    return;
  }
  runtime_log("free", "isolated-protected", ptr, allocation.requested_size,
              allocation.usable_size);
}

extern "C" void qs_free(void *ptr) {
  if (ptr == nullptr) {
    runtime_log("free", "null", ptr, 0, 0);
    return;
  }
  if (qs_is_isolated(ptr)) {
    qs_isolated_free(ptr);
    return;
  }
  runtime_log("free", "ordinary", ptr, 0, 0);
  free(ptr);
}
