# 重构与统一化实施计划

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** 按 spec `docs/superpowers/specs/2026-06-24-refactor-unification-design.md` 重构顶层构建/脚本/日志/clean/可移植性/文档,逐特性提交。

**Architecture:** profile 注册表 + 统一加固脚本(配置 JSON 路径为唯一输入);时间戳日志 + verify glob 最新;精细化 clean(禁用通配符);工具链环境变量化;中文 README 操作指南。

**Tech Stack:** bash、GNU make、Clang/LLVM 20。无 jq/python 依赖。

**前置基线:** 提交 #1(已有工作)已完成于 `b27fd1e`。本计划从 `f89c372`(spec 提交)开始。

---

## 文件结构

| 文件 | 职责 | 操作 |
|------|------|------|
| `AGENTS.md` | 用户命令规范 | 修改 |
| `config/profiles.sh` | profile 注册表(纯 shell,可 source) | 新建 |
| `scripts/build_hardened.sh` | 统一加固构建脚本 | 新建 |
| `scripts/build_hardened_wrapper.sh` | 旧 wrapper(quickSafe) | 删除 |
| `scripts/build_vulnerability_demo_c_heap_wrapper.sh` | 旧 wrapper | 删除 |
| `scripts/build_vulnerability_demo_c_three_samples_wrapper.sh` | 旧 wrapper | 删除 |
| `scripts/run_all.sh` | 运行脚本,改时间戳日志 | 修改 |
| `tests/verify.sh` | 验收脚本,改 glob 最新日志 | 修改 |
| `Makefile` | 顶层构建,clean 精细化 + 工具链 env 化 | 修改 |
| `README.md` | 中文操作指南 | 重写 |
| `.gitignore` | 忽略规则 | 检查/补充 |

---

## Task 1: F1 — AGENTS.md 命令规范

**Files:**
- Modify: `AGENTS.md`(「执行要求」段)

- [ ] **Step 1: 在「执行要求」段补充两条规范**

定位 `AGENTS.md` 末尾「执行要求」段,在现有两条之后追加:

```markdown
- 在用户需要执行的命令中,禁止使用任何重定向(`>`、`>>`、`2>&1`、`&>` 等)来保存日志。日志落盘必须由脚本或 Makefile target 内部完成,用户只负责触发执行。
- 禁止在命令行直接输入复杂的 shell 命令(管道串、`&&`/`;` 链、for 循环、命令替换嵌套等)。复杂逻辑必须固化为 `scripts/` 下的脚本或 Makefile target,用户只执行 `make <target>` 或单个脚本调用。
```

- [ ] **Step 2: 提交**

```bash
git add AGENTS.md
git commit -m "docs(agents): 禁止用户命令重定向与复杂 shell 命令"
```

---

## Task 2: F3 — profile 注册表

**Files:**
- Create: `config/profiles.sh`

- [ ] **Step 1: 新建 `config/profiles.sh`**

完整内容:

```sh
#!/usr/bin/env bash
# config/profiles.sh
# 加固构建 profile 注册表。由 scripts/build_hardened.sh source,不直接执行。
# 每个 profile 定义加固一个项目所需的全部参数,路径全相对 ROOT。
#
# lookup_profile <config-path>
#   成功: 设置并导出 DEMO_DIR / TARGET / BUILD_SUBDIR / LOG_NAME / LANG_KIND
#   失败: 打印错误到 stderr,返回非零
#
# 新增项目: 在 config/<name>.json 写目标配置,在此加一个 _p_<name>() 函数,并在 case 加一条分支。

lookup_profile() {
  case "$1" in
    config/targets.json)                            _p_quickSafe ;;
    config/vulnerability_demo_c_heap.json)          _p_vulc_heap ;;
    config/vulnerability_demo_c_three_samples.json) _p_vulc_three ;;
    *) echo "未注册的配置: $1" >&2; return 1 ;;
  esac
}

_p_quickSafe() {
  DEMO_DIR=demo/quickSafe
  TARGET=build/hardened_demo
  BUILD_SUBDIR=build/quickSafe-hardened
  LOG_NAME=pass
  LANG_KIND=cxx
}

_p_vulc_heap() {
  DEMO_DIR=demo/vulnerability_demo_c
  TARGET=build/vulnerability_demo_c_hardened
  BUILD_SUBDIR=build/vulnerability_demo_c-hardened
  LOG_NAME=vulnerability_demo_c-pass
  LANG_KIND=c
}

_p_vulc_three() {
  DEMO_DIR=demo/vulnerability_demo_c
  TARGET=build/vulnerability_demo_c_three_hardened
  BUILD_SUBDIR=build/vulnerability_demo_c-three-hardened
  LOG_NAME=vulnerability_demo_c_three_samples/pass
  LANG_KIND=c
}
```

- [ ] **Step 2: 提交**

```bash
git add config/profiles.sh
git commit -m "config: 新增加固构建 profile 注册表"
```

---

## Task 3: F3 — 统一加固构建脚本

**Files:**
- Create: `scripts/build_hardened.sh`

- [ ] **Step 1: 新建 `scripts/build_hardened.sh`**

完整内容(注意:本步先不含时间戳,时间戳在 Task 4 加入;此处用固定名 `$LOG_NAME.log` 占位,Task 4 改为时间戳):

```sh
#!/usr/bin/env bash
set -euo pipefail

# 统一加固构建脚本
# 用法: scripts/build_hardened.sh <config-path>
# <config-path> 为配置 JSON 路径,相对 ROOT(如 config/targets.json)。
# 该路径为唯一必填输入,其余参数由 config/profiles.sh 注册表查找。

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if [[ $# -ne 1 ]]; then
  echo "用法: $0 <config-path>" >&2
  exit 2
fi

CONFIG_PATH="$1"
if [[ ! -f "$CONFIG_PATH" ]]; then
  echo "配置文件不存在: $CONFIG_PATH" >&2
  exit 2
fi

source config/profiles.sh
lookup_profile "$CONFIG_PATH"

mkdir -p build logs
if [[ "$LOG_NAME" == */* ]]; then
  mkdir -p "logs/$(dirname "$LOG_NAME")"
fi

make pass

# 编译 runtime 为静态库
clang++ -std=c++17 -g -O0 -pthread -c runtime/qs_runtime.cpp -o build/qs_runtime.o
ar rcs build/libqs_runtime.a build/qs_runtime.o

PASS_LOG="logs/${LOG_NAME}.log"

rm -rf "$BUILD_SUBDIR" "$TARGET"

if [[ "$LANG_KIND" == "c" ]]; then
  REAL_CC="${QS_REAL_CC:-$(command -v clang)}"
  PATH="$ROOT/tools/quicksafe/bin:$PATH" \
  QS_REAL_CC="$REAL_CC" \
  QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
  QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
  QS_TARGET_CONFIG="$ROOT/$CONFIG_PATH" \
  QS_PASS_LOG="$ROOT/$PASS_LOG" \
    make -C "$DEMO_DIR" BUILD_DIR="$ROOT/$BUILD_SUBDIR" TARGET="$ROOT/$TARGET"
else
  REAL_CXX="${QS_REAL_CXX:-$(command -v clang++)}"
  PATH="$ROOT/tools/quicksafe/bin:$PATH" \
  QS_REAL_CXX="$REAL_CXX" \
  QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
  QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
  QS_TARGET_CONFIG="$ROOT/$CONFIG_PATH" \
  QS_PASS_LOG="$ROOT/$PASS_LOG" \
    make -C "$DEMO_DIR" BUILD_DIR="$ROOT/$BUILD_SUBDIR" TARGET="$ROOT/$TARGET"
fi

echo "OK $TARGET (日志: $PASS_LOG)"
```

- [ ] **Step 2: 赋予可执行权限**

```bash
chmod +x scripts/build_hardened.sh
```

- [ ] **Step 3: 提交**

```bash
git add scripts/build_hardened.sh
git commit -m "scripts: 新增统一加固构建脚本"
```

---

## Task 4: F3 — 删除旧 wrapper 并更新 Makefile 调用

**Files:**
- Delete: `scripts/build_hardened_wrapper.sh`
- Delete: `scripts/build_vulnerability_demo_c_heap_wrapper.sh`
- Delete: `scripts/build_vulnerability_demo_c_three_samples_wrapper.sh`
- Modify: `Makefile`(`hardened` target)

- [ ] **Step 1: 删除三个旧 wrapper**

```bash
git rm scripts/build_hardened_wrapper.sh
git rm scripts/build_vulnerability_demo_c_heap_wrapper.sh
git rm scripts/build_vulnerability_demo_c_three_samples_wrapper.sh
```

- [ ] **Step 2: 修改 `Makefile` 的 `hardened` target**

将:
```make
hardened: pass
	scripts/build_hardened_wrapper.sh
```
改为:
```make
# 加固构建: 经统一脚本以配置 JSON 路径为输入,透明拦截编译器
hardened: pass
	scripts/build_hardened.sh config/targets.json
```

- [ ] **Step 3: 验证加固构建可工作**

Run: `make hardened`
Expected: 退出码 0,生成 `build/hardened_demo`,打印 `OK build/hardened_demo (日志: logs/pass.log)`

- [ ] **Step 4: 提交**

```bash
git add Makefile
git commit -m "build: 统一加固入口为 build_hardened.sh,删除旧 wrapper"
```

---

## Task 5: F2 — 时间戳日志(build_hardened.sh)

**Files:**
- Modify: `scripts/build_hardened.sh`

- [ ] **Step 1: 引入时间戳,替换固定日志名**

将 `scripts/build_hardened.sh` 中的:
```sh
PASS_LOG="logs/${LOG_NAME}.log"
```
改为:
```sh
# 日志文件名包含时间戳,保留历史供审计
TS="$(date +%Y%m%d-%H%M%S)"
PASS_LOG="logs/${LOG_NAME}-${TS}.log"
```

- [ ] **Step 2: 验证加固构建生成时间戳日志**

Run: `make hardened`
Expected: `logs/` 下出现 `pass-YYYYMMDD-HHMMSS.log` 形式文件

- [ ] **Step 3: 提交**

```bash
git add scripts/build_hardened.sh
git commit -m "logs: 加固构建日志文件名包含时间戳"
```

---

## Task 6: F2 — 时间戳日志(run_all.sh)

**Files:**
- Modify: `scripts/run_all.sh`

- [ ] **Step 1: 修改 `run_all.sh` 使用时间戳日志**

将 `scripts/run_all.sh` 顶部的 `mkdir -p logs` 之后、`run_ok()` 之前插入时间戳变量:
```sh
TS="$(date +%Y%m%d-%H%M%S)"
```

将 `run_ok()` 中的:
```sh
  local log="logs/$(basename "$bin")-${mode}.log"
```
改为:
```sh
  local log="logs/$(basename "$bin")-${mode}-${TS}.log"
```

将 `run_fault()` 中的同样行做相同修改。

- [ ] **Step 2: 验证运行脚本生成时间戳日志**

Run: `make run-all`(需先 `make baseline` 和 `make hardened`)
Expected: `logs/` 下出现 `baseline_demo-normal-YYYYMMDD-HHMMSS.log`、`hardened_demo-heap-overflow-YYYYMMDD-HHMMSS.log` 等形式文件

- [ ] **Step 3: 提交**

```bash
git add scripts/run_all.sh
git commit -m "logs: 运行脚本日志文件名包含时间戳"
```

---

## Task 7: F2 — verify.sh 改 glob 最新日志

**Files:**
- Modify: `tests/verify.sh`

- [ ] **Step 1: 新增 `latest_log()` 函数并改写校验**

在 `tests/verify.sh` 的 `cd "$ROOT"` 之后插入:
```sh
# 取指定前缀的最新时间戳日志(不依赖固定文件名)
latest_log() {
  ls -t "$1"-*.log 2>/dev/null | head -1
}
```

将所有 `require_log ... logs/pass.log` 改为 `require_log ... "$(latest_log logs/pass)"`;
将所有 `require_log ... logs/hardened_demo-<mode>.log` 改为 `require_log ... "$(latest_log logs/hardened_demo-<mode>)"`。

具体替换:
- `require_log "rewrite heap name=target_heap" logs/pass.log` → `require_log "rewrite heap name=target_heap" "$(latest_log logs/pass)"`
- `require_log "rewrite stack name=target_stack" logs/pass.log` → `require_log "rewrite stack name=target_stack" "$(latest_log logs/pass)"`
- `require_log "rewrite free" logs/pass.log` → `require_log "rewrite free" "$(latest_log logs/pass)"`
- `require_log "alloc isolated" logs/hardened_demo-normal.log` → `require_log "alloc isolated" "$(latest_log logs/hardened_demo-normal)"`
- `require_log "free ordinary" logs/hardened_demo-normal.log` → `require_log "free ordinary" "$(latest_log logs/hardened_demo-normal)"`
- `require_log "signal=SIGSEGV" logs/hardened_demo-heap-overflow.log` → `require_log "signal=SIGSEGV" "$(latest_log logs/hardened_demo-heap-overflow)"`
- `require_log "signal=SIGSEGV" logs/hardened_demo-stack-overflow.log` → `require_log "signal=SIGSEGV" "$(latest_log logs/hardened_demo-stack-overflow)"`
- `require_log "signal=SIGSEGV" logs/hardened_demo-uaf.log` → `require_log "signal=SIGSEGV" "$(latest_log logs/hardened_demo-uaf)"`
- `require_log "concurrent-complete" logs/hardened_demo-concurrent.log` → `require_log "concurrent-complete" "$(latest_log logs/hardened_demo-concurrent)"`

- [ ] **Step 2: 完整验证**

Run: `make verify`
Expected: 打印 `VERIFY_OK quickSafe transparent wrapper hardening`

- [ ] **Step 3: 提交**

```bash
git add tests/verify.sh
git commit -m "tests: verify 通过 glob 取最新时间戳日志校验"
```

---

## Task 8: F4 — make clean 精细化(禁用通配符)

**Files:**
- Modify: `Makefile`

- [ ] **Step 1: 在 `Makefile` 顶部变量区新增生成物路径登记**

在 `DEMO_DIR := $(ROOT)/demo/quickSafe` 之后新增:
```make
# 生成物路径(精细化登记,不使用通配符)
PASS_SO           := $(BUILD)/QuickSafePass.so
RUNTIME_OBJ       := $(BUILD)/qs_runtime.o
RUNTIME_LIB       := $(BUILD)/libqs_runtime.a
SMOKE_BIN         := $(BUILD)/runtime_smoke
TEST_BIN          := $(BUILD)/runtime_test
BASELINE_BIN      := $(BUILD)/baseline_demo
HARDENED_BIN      := $(BUILD)/hardened_demo
BASELINE_SUBDIR   := $(BUILD)/quickSafe-baseline
HARDENED_SUBDIR   := $(BUILD)/quickSafe-hardened
VULC_HEAP_SUBDIR  := $(BUILD)/vulnerability_demo_c-hardened
VULC_HEAP_BIN     := $(BUILD)/vulnerability_demo_c_hardened
VULC_THREE_SUBDIR := $(BUILD)/vulnerability_demo_c-three-hardened
VULC_THREE_BIN    := $(BUILD)/vulnerability_demo_c_three_hardened
```

- [ ] **Step 2: 重写 `clean` target**

将:
```make
clean:
	rm -rf $(BUILD) logs/*.log
```
改为:
```make
# 清理顶层生成的动态链接库/静态库/目标文件/可执行及中间目录,保留日志供审计
clean:
	rm -f $(PASS_SO) $(RUNTIME_OBJ) $(RUNTIME_LIB) $(SMOKE_BIN) $(TEST_BIN) \
	      $(BASELINE_BIN) $(HARDENED_BIN) $(VULC_HEAP_BIN) $(VULC_THREE_BIN)
	rm -rf $(BASELINE_SUBDIR) $(HARDENED_SUBDIR) $(VULC_HEAP_SUBDIR) $(VULC_THREE_SUBDIR)
```

- [ ] **Step 3: 验证 clean 精细化**

Run: `make clean && ls build/ 2>&1 || echo "build 已清空"`
Expected: `build/` 下上述生成物被删除,目录为空或不存在;`logs/` 下日志保留。

验证日志保留:
Run: `ls logs/ | head`
Expected: 仍能看到时间戳日志文件。

- [ ] **Step 4: 提交**

```bash
git add Makefile
git commit -m "build: make clean 精细化删除生成物,保留日志"
```

---

## Task 9: F5 — 工具链环境变量化

**Files:**
- Modify: `Makefile`(`CXX`、`LLVM_CONFIG` 变量)

- [ ] **Step 1: 将直接赋值改为条件赋值**

将:
```make
CXX := clang++
LLVM_CONFIG := llvm-config
```
改为:
```make
CXX ?= clang++
LLVM_CONFIG ?= llvm-config
```

- [ ] **Step 2: 验证 env 覆盖生效**

Run: `CXX=clang++ LLVM_CONFIG=llvm-config make pass`
Expected: 退出码 0,正常生成 `build/QuickSafePass.so`

- [ ] **Step 3: 提交**

```bash
git add Makefile
git commit -m "build: 工具链改为环境变量可覆盖"
```

---

## Task 10: F6 — 中文 README 操作指南

**Files:**
- Modify: `README.md`(重写)

- [ ] **Step 1: 重写 `README.md` 为中文操作指南**

完整内容:

```markdown
# quickSafe 定向内存对象隔离 Demo

本仓库实现定向内存对象隔离的原型:将显式选定的分配点路由到带 guard page 的隔离分配器,普通堆/栈对象保持原路径。demo 覆盖堆对象、栈对象、普通对象、目标对象、跨文件流、回调式访问、多释放路径与并发执行。

## 目录结构

- `demo/quickSafe/`: 自包含 C++ demo(子模块,有自己的 Makefile 与源码)。
- `demo/vulnerability_demo_c/`: 自包含 C demo(子模块)。
- `runtime/`: guard page 隔离分配器与统一 free 包装。
- `pass/`: LLVM 20 New Pass Manager 插件。
- `config/`: 目标配置 JSON 与加固 profile 注册表。
- `scripts/`: 顶层构建与运行脚本。
- `tools/quicksafe/`: 透明编译器 wrapper(拦截 clang/clang++ 注入 pass)。
- `tests/`: smoke 与验收脚本。
- `docs/`: 设计、计划与测试报告。
- `logs/`: 生成的 pass 与 runtime 日志(时间戳命名,`make clean` 不删除)。

## 前置依赖

- Clang/LLVM 20
- `llvm-config`
- GNU make
- 支持 `mmap` 与 `mprotect` 的 Linux 环境

## 操作指南

以下命令均在仓库根目录执行。命令均为单一 `make` target 或单个脚本调用,不含重定向与复杂 shell 链。

### 一键构建并验收

```sh
make verify
```
解释: 构建 pass、runtime 自测、baseline demo、hardened demo,运行全部模式并校验关键证据。成功时打印 `VERIFY_OK`。

### 仅构建(不运行)

```sh
make all
```
解释: 构建 pass、runtime smoke、baseline、hardened 四项产物到 `build/`。

### 单独构建加固版 demo

```sh
make hardened
```
解释: 调用 `scripts/build_hardened.sh config/targets.json`,经透明编译器 wrapper 加固 quickSafe demo,产物为 `build/hardened_demo`,日志为 `logs/pass-<时间戳>.log`。

### 加固其他项目(以配置 JSON 路径为唯一输入)

```sh
scripts/build_hardened.sh config/vulnerability_demo_c_heap.json
```
解释: 以配置 JSON 路径为输入,`config/profiles.sh` 注册表自动查找对应 demo 目录、target、日志名;新增项目只需在注册表加一条条目。

### 运行全部模式

```sh
make run-all
```
解释: 运行 baseline 与 hardened 各模式,正常模式期望 exit 0,故障模式期望 exit 111;日志写入 `logs/<bin>-<mode>-<时间戳>.log`。

### 清理生成物(保留日志)

```sh
make clean
```
解释: 精细化删除 `build/` 下登记的动态链接库、静态库、目标文件、可执行与中间目录;不删除 `logs/` 下任何日志,历史日志保留供审计。

## 环境变量覆盖

默认工具链为 `clang++` 与 `llvm-config`,可通过环境变量覆盖:

```sh
CXX=/path/to/clang++ LLVM_CONFIG=/path/to/llvm-config make pass
```
解释: 用于工具链不在默认 PATH 或需指定版本的场景。

## docker 移植

1. 将本仓库拷贝进容器。
2. 安装 Clang/LLVM 20、make。
3. 在仓库根目录执行 `make verify`。

脚本内所有路径均相对仓库根目录(`ROOT` 由 `BASH_SOURCE` 推导),无硬编码绝对路径,可直接在容器内运行。

## 局限性

这是 demo 范围的原型。LLVM pass 处理 `demo/quickSafe/` 中的受控源码形态,不是通用 C/C++ 源码修复工具或全程序内存安全系统。
```

- [ ] **Step 2: 提交**

```bash
git add README.md
git commit -m "docs: 重写 README 为中文操作指南"
```

---

## Task 11: 最终验证

- [ ] **Step 1: 完整验收**

Run: `make verify`
Expected: 打印 `VERIFY_OK quickSafe transparent wrapper hardening`

- [ ] **Step 2: 验证 clean 保留日志**

Run: `make clean && ls logs/ | head`
Expected: 时间戳日志仍存在

- [ ] **Step 3: 验证提交历史**

Run: `git log --oneline -12`
Expected: 看到 Task 1~10 的逐特性提交

---

## 自审记录

- spec 覆盖: F1→Task1, F3→Task2/3/4, F2→Task5/6/7, F4→Task8, F5→Task9, F6→Task10。全覆盖。
- 无占位符: 所有步骤含完整代码或确切命令。
- 命名一致: `lookup_profile`、`latest_log`、`LOG_NAME`、`LANG_KIND`、`BUILD_SUBDIR` 在各 Task 间一致。
