# AGENTS.md

## 项目目标

本仓库产出三个文件，用于对任意 C/C++ 项目进行定向内存对象隔离加固：

1. `QuickSafePass.so` — LLVM Pass 插件，编译期被 `clang`/`clang++` 通过 `-fpass-plugin=` 加载，重写目标分配点
2. `libqs_runtime.a` — 隔离分配器静态库，链接进目标程序提供 `qs_isolated_malloc_mode`/`qs_free`/`qs_isolated_free` 等符号
3. `example.json` — 示例配置文件，演示目标分配点配置格式

## 当前状态

- 根项目仅产出上述三个文件，不涉及 demo 的编译、运行或验证逻辑
- `make build` 在 `build/` 目录下产出三个文件（仅当前机器架构）
- `tests/` 目录包含独立的测试程序（单一 C 文件 + Makefile），验证 pass 和 runtime 协同工作
- demo 项目（`demo/quickSafe/`、`demo/vulnerability_demo_c/`）独立管理自身的构建和运行逻辑
- `docs/` 目录在 git 中忽略
- `scripts/` 和 `config/` 目录已删除

## 重要路径

- `Makefile`：根项目构建入口，`make build` 产出三个文件
- `pass/QuickSafePass.cpp`：LLVM Pass 实现
- `runtime/qs_runtime.cpp` + `runtime/qs_runtime.h`：隔离分配器实现
- `tests/test.c`：测试源文件（单一 C 文件，与 demo 无关）
- `tests/Makefile`：测试构建和运行入口
- `build/`：构建产物目录（gitignore）
- `demo/quickSafe/`：独立 demo 项目，有自己的 Makefile
- `demo/vulnerability_demo_c/`：独立 C demo 项目
- `tools/quicksafe/`：编译器 wrapper（可选，demo 可直接使用 flag 替代）

## 构建方式

```sh
make build
```

产出：
- `build/QuickSafePass.so`
- `build/libqs_runtime.a`
- `build/example.json`

## 测试方式

```sh
cd tests
make all
make run
```

测试流程：编译 `test.c`（注入 Pass + 链接 Runtime）→ 运行 → 校验 Pass 重写日志和程序退出码。

## 外部项目使用方式

将三个文件放置到外部项目中，使用以下命令编译加固后的程序：

```sh
QS_TARGET_CONFIG=<配置文件路径> \
clang -fpass-plugin=<QuickSafePass.so 路径> -Xclang -disable-O0-optnone \
  -g -O0 <源文件> -o <输出> <libqs_runtime.a 路径> -lstdc++ -lpthread
```

## Git 与生成文件

- 从仓库根目录提交
- 不提交以下目录的生成产物：
  - `build/`
  - `logs/`
  - `demo/quickSafe/build/`
  - `docs/`（已在 .gitignore 中忽略）

## 执行要求

在运行程序时，禁止现场编写和执行任何 shell 脚本，应当将执行命令写入到 Makefile 中，并通过 `make` 命令来执行。禁止直接在命令行中输入编译和运行命令。

在 Makefile 中使用中文对命令进行说明

- 在用户需要执行的命令中，禁止使用任何重定向（`>`、`>>`、`2>&1`、`&>` 等）来保存日志。日志落盘必须由脚本或 Makefile target 内部完成，用户只负责触发执行。
- 禁止在命令行直接输入复杂的 shell 命令（管道串、`&&`/`;` 链、for 循环、命令替换嵌套等）。复杂逻辑必须固化为 Makefile target，用户只执行 `make <target>`。

## 中文

使用中文对文档进行说明
