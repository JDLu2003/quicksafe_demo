# QuickSafe Runtime 完整特性实现计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 完整实现 QuickSafe guard-page 隔离分配器的七项核心特性（guard region、单页 weaving、多页 buddy、underflow/overflow 模式、释放后保护 + quarantine、heap/stack/global 支持、释放包装器），仅修改 runtime 和 runtime 自测代码。

**Architecture:** 启动时预留两段 guard region（单页池 + 多页池），全部 PROT_NONE。单页对象用 weaving layout + free slot 列表；多页对象用 buddy allocator。释放时恢复 PROT_NONE，单页随机复用、多页 ring quarantine。qs_free 通过地址范围判断分派。

**Tech Stack:** C++17, pthread, mmap/mprotect, std::mutex, std::unordered_map, std::deque, fork（测试）

---

## 文件结构

| 文件 | 职责 |
|------|------|
| `runtime/qs_runtime.h` | 公开 API 声明（保留 + 新增） |
| `runtime/qs_runtime.cpp` | 完整 runtime 实现 |
| `tests/runtime_test.cpp` | 完整 runtime 自测（fork 测试 fault） |
| `Makefile` | 新增 `runtime-test` 目标（中文注释） |

---

### Task 1: Guard Region 预留与基础结构

**Files:**
- Modify: `runtime/qs_runtime.h`
- Modify: `runtime/qs_runtime.cpp`

- [ ] **Step 1: 在 qs_runtime.h 中新增 API 声明**

添加模式常量和新函数声明：

```c
#define QS_MODE_UNDERFLOW 0
#define QS_MODE_OVERFLOW  1

void *qs_isolated_malloc_mode(size_t size, int mode);
void  qs_set_multi_quarantine_capacity(size_t cap);
int   qs_in_guard_region(const void *ptr);
int   qs_protect_range(void *addr, size_t size);
void *qs_isolated_global(size_t size);
```

- [ ] **Step 2: 在 qs_runtime.cpp 中预留 guard region**

在匿名 namespace 中添加两个全局 mmap 区域和初始化函数：

```cpp
constexpr size_t SINGLE_POOL_SIZE = 1ULL << 28; // 256MB
constexpr size_t MULTI_POOL_SIZE  = 1ULL << 30; // 1GB

char *g_single_pool = nullptr;
size_t g_single_pool_size = 0;
char *g_multi_pool = nullptr;
size_t g_multi_pool_size = 0;
int g_default_mode = QS_MODE_UNDERFLOW;
```

在 constructor 中 mmap 两个区域（PROT_NONE），读取 `QS_DEFAULT_MODE` 环境变量。

- [ ] **Step 3: 实现 qs_in_guard_region 和 qs_protect_range**

```cpp
int qs_in_guard_region(const void *ptr) {
  // 检查 ptr 是否落在 g_single_pool 或 g_multi_pool 范围内
}
int qs_protect_range(void *addr, size_t size) {
  // mprotect addr..addr+size 为 PROT_NONE
}
```

- [ ] **Step 4: 验证编译通过**

Run: `make runtime-test`（先建目标，见 Task 7）

---

### Task 2: 单页对象 Weaving Layout + Underflow/Overflow

**Files:**
- Modify: `runtime/qs_runtime.cpp`

- [ ] **Step 1: 实现单页 free slot 管理**

weaving layout：偶数页为对象页，奇数页为 guard page。维护 `std::vector<size_t> g_single_free_slots`（对象页索引）。

- [ ] **Step 2: 实现单页分配（含 underflow/overflow 定位）**

underflow：对象放在对象页起始，`user = object_page`。
overflow：对象放在对象页末尾，`user = object_page + page - size`。

分配时 mprotect 对象页为 RW，记录元数据。

- [ ] **Step 3: 实现单页释放**

mprotect 对象页为 PROT_NONE，标记 freed，加入 free slot（供随机复用）。

---

### Task 3: 多页对象 Buddy Allocator

**Files:**
- Modify: `runtime/qs_runtime.cpp`

- [ ] **Step 1: 实现 buddy allocator 数据结构**

按 order（2^k 页）分级的 free list。初始为一块最大 order。

- [ ] **Step 2: 实现多页分配**

计算对象需要的页数 N，向 buddy 申请满足 N+2（含 guard）的最小块。mprotect 对象页为 RW，guard page 保持 NONE。

- [ ] **Step 3: 实现多页释放**

mprotect 对象页为 PROT_NONE，buddy free + 合并。

---

### Task 4: Quarantine

**Files:**
- Modify: `runtime/qs_runtime.cpp`

- [ ] **Step 1: 单页 pseudo-quarantine**

释放的对象页加入 free list，分配时随机选择 slot（而非顺序），引入随机延迟。

- [ ] **Step 2: 多页 ring-based quarantine**

`std::deque<void*> g_multi_quarantine`，容量默认 16。释放的 block 进 ring；ring 满时最旧 block 回收进 buddy。

- [ ] **Step 3: 实现 qs_set_multi_quarantine_capacity**

---

### Task 5: qs_free 分派与 qs_is_isolated

**Files:**
- Modify: `runtime/qs_runtime.cpp`

- [ ] **Step 1: qs_free 用 guard region 范围判断分派**

- [ ] **Step 2: qs_is_isolated 用元数据 map 查询**

---

### Task 6: Global API

**Files:**
- Modify: `runtime/qs_runtime.cpp`

- [ ] **Step 1: 实现 qs_isolated_global**

在 guard region 中分配持久隔离区域（不进 quarantine）。

---

### Task 7: Runtime 测试与 Makefile

**Files:**
- Create: `tests/runtime_test.cpp`
- Modify: `Makefile`

- [ ] **Step 1: 编写完整 runtime 测试**

用 fork 测试 fault 场景，覆盖：基本分配释放、单页 underflow/overflow 越界、多页越界、UAF、double-free、quarantine、并发、qs_free 混合、global API。

- [ ] **Step 2: 在 Makefile 中添加 runtime-test 目标（中文注释）**

```makefile
# 构建并运行 runtime 完整自测
runtime-test: $(BUILD)/runtime_test
	$(BUILD)/runtime_test

$(BUILD)/runtime_test: tests/runtime_test.cpp runtime/qs_runtime.cpp runtime/qs_runtime.h | $(BUILD)
	$(CXX) -std=c++17 -g -O0 -pthread -I$(ROOT) tests/runtime_test.cpp runtime/qs_runtime.cpp -o $@
```

- [ ] **Step 3: 运行并验证全部通过**

Run: `make runtime-test`
Expected: 全部测试 PASS，退出码 0
