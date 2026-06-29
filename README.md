# QuickSafe

## 项目简介

QuickSafe 是一个定向内存对象隔离加固工具。它由两部分组成：

1. **LLVM Pass 插件**（`QuickSafePass.so`）——在编译期或 LTO 链接后整模块 IR 阶段扫描源程序的 LLVM IR，按配置文件指定的"文件:行号"找到目标分配点（堆 `malloc` 或栈 `alloca`），将其重写为对隔离分配器的调用。所有 `free` 调用也会被改写为统一的 `qs_free`，由运行时判断走隔离路径还是普通路径。

2. **隔离分配器运行时**（`libqs_runtime.a`）——提供 `qs_isolated_malloc_mode` / `qs_free` / `qs_isolated_free` 的实现，并为 LTO 栈对象提升导出 `guard_malloc` / `guard_free`。隔离对象被放置在带保护页的内存池中（单页池采用交错布局，多页池采用 buddy 分配），越界访问或释放后使用会触发 `SIGSEGV`，从而将漏洞利用转化为可观测的崩溃。

这两个文件协同工作：Pass 负责在编译期改写 IR，Runtime 负责在运行期提供隔离分配与保护。源程序本身不需要任何修改，也不需要包含任何 QuickSafe 头文件。

## 产出文件

在项目根目录执行 `make build` 后，`build/` 目录下产出三个文件：

| 文件 | 作用 | 使用阶段 |
|------|------|----------|
| `QuickSafePass.so` | LLVM Pass 插件，重写目标分配点 | 编译期，被 `clang`/`clang++` 通过 `-fpass-plugin=` 加载 |
| `libqs_runtime.a` | 隔离分配器静态库 | 链接期，追加在链接命令末尾，提供 `qs_*` 符号 |
| `example.json` | 示例目标配置 | 编译期，通过 `QS_TARGET_CONFIG` 环境变量传递给 Pass |

## 如何使用这两个文件

### 第 1 步：构建产出

```sh
make build
```

产出 `build/QuickSafePass.so`、`build/libqs_runtime.a`、`build/example.json`。

### 第 2 步：编写目标配置文件

配置文件是一个 JSON 数组，每个条目指定一个需要隔离的分配点：

```json
[
  {
    "file": "src/example.c",
    "line": 10,
    "kind": "heap",
    "name": "target_heap",
    "action": "heap-replace",
    "mode": "underflow"
  },
  {
    "file": "src/example.c",
    "line": 15,
    "kind": "stack",
    "name": "target_stack",
    "action": "stack-promote",
    "bytes": 4096,
    "mode": "underflow"
  }
]
```

字段说明：

| 字段 | 含义 |
|------|------|
| `file` | 源文件路径（Pass 用后缀匹配，写相对路径即可） |
| `line` | 目标分配语句所在行号 |
| `kind` | `heap`（堆 malloc）或 `stack`（栈 alloca） |
| `name` | 目标名称，仅用于日志标识 |
| `action` | `heap-replace`（堆替换）或 `stack-promote`（栈提升到堆） |
| `bytes` | 仅 `stack` 需要，栈数组字节数（用于辅助匹配） |
| `mode` | `underflow`（对象置于页首，向右越界撞保护页）或 `overflow`（对象置于页尾，向左越界撞保护页） |

### 第 3 步：编译并链接

**关键点**：源码必须用 `-g` 编译（Pass 依赖调试信息定位文件:行号），且需要 `-Xclang -disable-O0-optnone`（否则 `-O0` 下 Pass 不运行）。

```sh
QS_TARGET_CONFIG=<你的配置文件.json> \
clang -g -O0 \
  -fpass-plugin=<QuickSafePass.so 路径> \
  -Xclang -disable-O0-optnone \
  <你的源文件.c> -o <输出程序> \
  <libqs_runtime.a 路径> -lstdc++ -lpthread
```

说明：
- `-fpass-plugin=` 让 `clang` 在编译期 `dlopen` 加载 Pass 插件
- `QS_TARGET_CONFIG` 环境变量告诉 Pass 去哪里读目标配置
- `libqs_runtime.a` 必须放在链接命令中，提供被重写后的符号实现
- `-lstdc++ -lpthread` 是 Runtime 库的依赖（Runtime 用 C++ 实现，内部用 pthread）

### 第 4 步：运行加固后的程序

加固后的程序行为与原程序一致，但当攻击者对目标对象进行越界读写或释放后使用时，会触发 `SIGSEGV`（退出码 111），而不是被成功利用。

## 测试

项目自带一个独立的测试程序，验证 Pass 和 Runtime 协同工作：

```sh
cd tests
make all
make run
```

测试使用 `test.c`（单一 C 文件，第 6 行 heap malloc、第 9 行 stack 数组），编译时注入 Pass 并链接 Runtime，运行后校验 Pass 重写日志和程序退出码。

LTO 栈对象提升验证：

```sh
cd tests
make run-lto
```

`run-lto` 会生成带时间戳的 `test_lto_pass_*.log` 和 `test_lto_run_*.log`。当前本地验证路径使用 `clang -flto -emit-llvm` 生成 bitcode、`llvm-link` 合并为链接后整模块 IR、`opt -load-pass-plugin -passes=quick-safe-pass` 运行 Pass，再生成对象并链接 Runtime。

## 目录结构

```
quickSafe_demo/
├── Makefile              # make build 产出三个文件
├── pass/QuickSafePass.cpp  # LLVM Pass 实现
├── runtime/              # 隔离分配器实现
│   ├── qs_runtime.cpp
│   └── qs_runtime.h
├── tests/                # 独立测试（与 demo 无关）
│   ├── test.c
│   └── Makefile
├── build/                # 构建产物（gitignore）
└── demo/                 # 独立 demo 项目，自行管理构建
```

## 限制

- `QuickSafePass.so` 的架构必须与执行编译的 `clang` 进程架构一致（Pass 是被 `clang` 通过 `dlopen` 加载的插件）
- 源码必须用 `-g` 编译，Pass 依赖 `DebugLoc` 提取文件名和行号来匹配配置
- 需要使用 LLVM 20 及以上版本的 `clang`（与 Pass 插件 API 版本匹配）
