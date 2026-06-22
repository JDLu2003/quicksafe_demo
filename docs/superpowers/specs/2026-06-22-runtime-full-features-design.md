# QuickSafe Runtime 完整特性设计

## 目标

完整实现 QuickSafe guard-page 隔离分配器的七项核心特性，仅修改 `runtime/` 和 runtime 自测代码，不依赖外部 demo/pass 验证。

## 范围

- 修改：`runtime/qs_runtime.h`、`runtime/qs_runtime.cpp`
- 修改：`tests/runtime_test.cpp`（新增完整 runtime 自测）
- 修改：顶层 `Makefile`（新增 `runtime-test` 目标，中文注释）
- 不修改：demo、pass、scripts、config、tools

## 特性设计

### 1. Guard Region 预留

程序启动时（`__attribute__((constructor))`）通过 `mmap` 预留两段连续虚拟地址空间，全部 `PROT_NONE`：

| 区域 | 大小 | 用途 |
|------|------|------|
| 单页池 | 256 MB | weaving layout，服务 ≤1 页对象 |
| 多页池 | 1 GB | buddy allocator，服务 >1 页对象 |

分配时在 guard region 中选择位置，把对象所在页设为 `PROT_READ|PROT_WRITE`，周围页面保持 `PROT_NONE`。释放时恢复 `PROT_NONE`，旧指针访问触发 fault。

### 2. 单页对象：Weaving Layout

对象 ≤1 页时使用单页池。布局：

```
[ obj page: RW ][ guard page: NONE ][ obj page: RW ][ guard page: NONE ] ...
```

- 每个对象页两侧均有 guard page，相邻对象共享中间 guard page。
- 维护一个 free slot 列表（可用对象页索引）。
- 对象独占整页，页内 padding 不含其他对象。

### 3. 多页对象：Buddy Allocator

对象 >1 页时使用多页池。按页粒度的 buddy allocator：

- 多页池总页数取 2 的幂次。
- 维护按 order（2^k 页）分级的 free list。
- 分配 N 个对象页时：额外保留左右各 1 guard page，向 buddy 申请满足 `N+2` 页的最小块（向上取整到 2 的幂），把对象页设为 RW，guard page 保持 NONE。
- 维护元数据记录对象大小，释放时据此回收。

布局：

```
[ left guard: NONE ][ object pages: RW ... ][ right guard: NONE ]
```

### 4. Underflow / Overflow 模式（可配置）

页内对象位置影响检测效果。两种模式：

| 模式 | 对象位置 | 布局 | 检测方向 |
|------|----------|------|----------|
| underflow（默认） | 页起始 | `[guard][object][padding]` | 向前越界 `buf[-1]` |
| overflow | 页末尾 | `[padding][object][guard]` | 向后越界 `buf[size]` |

配置方式：
- 环境变量 `QS_DEFAULT_MODE=underflow|overflow` 设置全局默认模式。
- `qs_isolated_malloc_mode(size, mode)` 逐次调用指定模式。
- `qs_isolated_malloc(size)` 使用全局默认模式。

### 5. 释放后保护与 Quarantine

释放时对象页恢复 `PROT_NONE`，UAF 访问触发 SIGSEGV。

| 对象类型 | quarantine 策略 |
|----------|----------------|
| 单页对象 | pseudo-quarantine：freed slot 加入 free list，分配时随机复用，引入随机延迟 |
| 多页对象 | ring-based quarantine：freed block 进入 ring buffer（默认容量 16），ring 满后最旧 block 回收进 buddy allocator |

`qs_set_multi_quarantine_capacity(cap)` 可配置 ring 容量。

### 6. Heap / Stack / Global 支持

| 来源 | runtime 支持 |
|------|-------------|
| heap | `qs_isolated_malloc` / `qs_isolated_free`（pass 替换 malloc） |
| stack | `qs_isolated_malloc` + `qs_isolated_free`（pass 提升 alloca，在 return 前插入 free） |
| global | `qs_protect_range(addr, size)` — 对指定地址范围设置 `PROT_NONE` guard page；`qs_isolated_global(size)` — 在 guard region 中分配持久隔离区域 |

### 7. 释放包装器

`qs_free(ptr)`：
1. 若 `ptr` 落在 guard region 地址范围内 → `qs_isolated_free(ptr)`
2. 否则 → 普通 `free(ptr)`

`qs_in_guard_region(ptr)` 返回指针是否在任一 guard region 内。

## API

### 保留（向后兼容）

```c
void *qs_isolated_malloc(size_t size);
void qs_isolated_free(void *ptr);
void qs_free(void *ptr);
int qs_is_isolated(void *ptr);
size_t qs_page_size(void);
void qs_install_segv_handler(void);
```

### 新增

```c
#define QS_MODE_UNDERFLOW 0
#define QS_MODE_OVERFLOW  1

void *qs_isolated_malloc_mode(size_t size, int mode);
void  qs_set_multi_quarantine_capacity(size_t cap);
int   qs_in_guard_region(const void *ptr);
int   qs_protect_range(void *addr, size_t size);
void *qs_isolated_global(size_t size);
```

## 并发控制

沿用单一 `std::mutex g_mu` 保护所有共享元数据（allocations map、free lists、buddy free lists、quarantine ring）。系统调用（`mmap`/`mprotect`）在锁外执行。

## 验证

`tests/runtime_test.cpp` 使用 `fork` 测试 fault 场景：

| 测试 | 验证 |
|------|------|
| 基本分配释放 | 隔离对象可读写，`qs_is_isolated` 返回 1 |
| 普通对象分派 | `qs_free` 对普通指针走 `free` |
| 单页 underflow 越界 | `buf[-1]` → SIGSEGV（exit 111） |
| 单页 overflow 越界 | `buf[size]` → SIGSEGV |
| 多页对象分配 | >1 页对象可读写，guard page 越界 → SIGSEGV |
| UAF | 释放后访问 → SIGSEGV |
| double-free | 重复释放输出错误日志，不崩溃 |
| quarantine 复用 | 单页 freed slot 被随机复用；多页 ring 满后回收 |
| 并发 | 多线程分配/释放，元数据一致 |
| qs_free 混合 | 同一入口处理隔离和普通对象 |
| global API | `qs_protect_range` / `qs_isolated_global` 可用 |

通过 Makefile `runtime-test` 目标编译运行（中文注释）。

## 限制

- 仅验证 runtime 自身正确性，不验证 demo/pass 集成。
- global 的 pass 侧接线不在本次范围。
- 页内 padding 仍可访问（对象独占页，padding 不含其他对象）。
