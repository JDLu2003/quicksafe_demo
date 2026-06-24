# 重构与统一化设计

- 日期: 2026-06-24
- 状态: 已批准
- 范围: 顶层 Makefile、scripts/、tools/quicksafe/、config/、tests/verify.sh、AGENTS.md、README.md
- 不在范围内: demo/quickSafe 与 demo/vulnerability_demo_c 的源码与各自 Makefile(硬约束: demo 不得感知加固)

## 1. 背景与动机

当前仓库存在以下问题:

1. 三个近乎重复的加固构建 wrapper 脚本(`scripts/build_hardened_wrapper.sh`、`scripts/build_vulnerability_demo_c_heap_wrapper.sh`、`scripts/build_vulnerability_demo_c_three_samples_wrapper.sh`),每个都重复实现"make pass → 编译 runtime → 设 PATH/QS_* → make -C demo"流程,仅 demo 目录、target、配置路径不同。
2. 日志文件名无时间戳(`logs/pass.log`、`logs/hardened_demo-normal.log`),多次运行相互覆盖,无法审计历史。
3. `make clean` 删除 `logs/*.log`,与日志审计需求冲突。
4. `scripts/build_vulnerability_demo_c_three_samples_wrapper.sh` 硬编码 `/usr/bin/clang`,移植性差(物理机/虚拟机/docker 路径可能不同)。
5. 顶层 `Makefile` 的 `CXX := clang++`、`LLVM_CONFIG := llvm-config` 用直接赋值,无法被环境变量覆盖。
6. AGENTS.md 未约束用户命令的复杂度与日志重定向方式。
7. README.md 为英文且缺少面向用户的中文操作指南。

## 2. 目标

- F1: 在 AGENTS.md 补充用户命令规范(禁止重定向保存日志、禁止复杂 shell 命令)。
- F2: 日志文件名包含时间戳,`tests/verify.sh` 通过 glob 最新文件兼容。
- F3: 加固构建脚本统一为 `scripts/build_hardened.sh <config-path>`,以配置 JSON 路径为唯一必填输入;多项目差异由 `config/profiles.sh` 注册表承载。
- F4: `make clean` 删除生成的动态链接库/静态库/目标文件等构建产物,但**不删除日志**。
- F5: 项目可泛化移植(物理机/虚拟机/docker):路径全相对 ROOT,工具链由环境变量覆盖,去掉硬编码绝对路径。
- F6: 重写 `README.md` 为中文操作指南,给出用户需执行的命令并对每条命令配文字解释。

## 3. 非目标

- 不修改 demo 子模块源码或其 Makefile(硬约束)。
- 不引入 demo 对 pass/runtime 宏、头、构建变量的依赖(硬约束)。
- 不在顶层 Makefile 直接枚举 `demo/*/src/*.cpp`(硬约束)。
- 不直接给 demo 加 `-fpass-plugin`(硬约束)。
- 不引入 `jq`/python 等外部依赖解析配置(profile 注册表用纯 shell case)。

## 4. 设计

### 4.1 F1 — AGENTS.md 命令规范

在 AGENTS.md「执行要求」段补充两条:

1. 用户需执行的命令中**禁止使用任何重定向保存日志**(`>`、`>>`、`2>&1`、`&>` 等);日志落盘由脚本或 Makefile target 内部完成,用户只负责触发执行。
2. **禁止在命令行直接输入复杂 shell 命令**(管道串、`&&`/`;` 链、for 循环、命令替换嵌套等);复杂逻辑必须固化为 `scripts/` 下脚本或 Makefile target,用户只执行 `make <target>` 或单个脚本调用。

### 4.2 F3 — 统一加固构建脚本 + profile 注册表(核心)

#### 4.2.1 profile 注册表: `config/profiles.sh`

纯 shell 可 source 的中央注册表,零外部依赖。每个 profile 定义加固一个项目所需的全部参数,路径全相对 ROOT:

```sh
# config/profiles.sh
# 由 scripts/build_hardened.sh source,不直接执行

# lookup_profile <config-path>
# 成功: 设置并导出 DEMO_DIR / TARGET / BUILD_SUBDIR / LOG_NAME / LANG_KIND
# 失败: 打印错误到 stderr,返回非零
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

新增项目 = 在 `config/<name>.json` 写目标配置 + 在 `profiles.sh` 加一个 `_p_<name>()` 函数 + 一条 case 分支。

#### 4.2.2 统一脚本: `scripts/build_hardened.sh`

接口:
```
scripts/build_hardened.sh <config-path>
```
`<config-path>` 为唯一必填参数,相对 ROOT。

流程:
1. 推导 `ROOT`, `cd "$ROOT"`。
2. 校验参数存在且文件存在。
3. `source config/profiles.sh`,`lookup_profile "$1"`。
4. `mkdir -p build logs/$(dirname $LOG_NAME)`。
5. `make pass`(构建 `build/QuickSafePass.so`)。
6. 编译 runtime: `clang++ -std=c++17 -g -O0 -pthread -c runtime/qs_runtime.cpp -o build/qs_runtime.o`;`ar rcs build/libqs_runtime.a build/qs_runtime.o`。
7. 生成时间戳 `TS=$(date +%Y%m%d-%H%M%S)`,日志路径 `logs/$LOG_NAME-$TS.log`。
8. 清理上轮 hardened 产物: `rm -rf $BUILD_SUBDIR $TARGET`。
9. 根据 `LANG_KIND` 选 `QS_REAL_CC` 或 `QS_REAL_CXX`(均 `command -v` + env 覆盖,无硬编码绝对路径)。
10. 设置环境并执行:
    ```sh
    PATH="$ROOT/tools/quicksafe/bin:$PATH" \
    QS_REAL_CC/QS_REAL_CXX=... \
    QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
    QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
    QS_TARGET_CONFIG="$ROOT/$1" \
    QS_PASS_LOG="$ROOT/logs/$LOG_NAME-$TS.log" \
      make -C "$DEMO_DIR" BUILD_DIR="$ROOT/$BUILD_SUBDIR" TARGET="$ROOT/$TARGET"
    ```
11. 成功后打印日志路径。

#### 4.2.3 删除旧 wrapper

删除以下三个文件,由 `scripts/build_hardened.sh` 取代:
- `scripts/build_hardened_wrapper.sh`
- `scripts/build_vulnerability_demo_c_heap_wrapper.sh`
- `scripts/build_vulnerability_demo_c_three_samples_wrapper.sh`

#### 4.2.4 调用方更新

- `Makefile` 的 `hardened` target: `scripts/build_hardened_wrapper.sh` → `scripts/build_hardened.sh config/targets.json`。
- `scripts/build.sh`: 不变(仍调 `make -B all`,`all` 含 `hardened`)。
- `tests/verify.sh`: 不直接调 wrapper,经 `build.sh` 间接调,无需改(但日志路径校验改由 F2 处理)。

### 4.3 F2 — 时间戳日志 + verify glob

#### 4.3.1 时间戳格式

`YYYYMMDD-HHMMSS`,如 `logs/pass-20260624-103015.log`。

#### 4.3.2 写日志处

- `scripts/build_hardened.sh`: `logs/$LOG_NAME-$TS.log`(见 4.2.2)。
- `scripts/run_all.sh`: `logs/$(basename "$bin")-${mode}-$TS.log`。

#### 4.3.3 verify.sh 兼容

`tests/verify.sh` 不再用固定路径,改用 `latest_log()` 函数取最新:

```sh
latest_log() {
  ls -t "$1"-*.log 2>/dev/null | head -1
}
```

校验处改为:
```sh
require_log "rewrite heap name=target_heap" "$(latest_log logs/pass)"
```

不引入软链接(用户选择: 仅时间戳文件 + verify glob)。`make clean` 不删日志(见 F4),历史时间戳日志全保留供审计。

### 4.4 F4 — make clean(精细化,禁用通配符)

当前:
```make
clean:
	rm -rf $(BUILD) logs/*.log
```

问题: `logs/*.log` 使用 `*` 通配符匹配,且会删除日志。

约束: **清空操作禁止使用 `*` 通配符匹配**,必须明确列出每个生成物的完整路径,精细化删除根目录项目生成的文件。这样避免误伤、可审计、新增生成物时显式登记。

改为用命名变量登记每个生成物,`clean` 逐项删除:
```make
# 生成物路径(精细化登记,不使用通配符)
PASS_SO          := $(BUILD)/QuickSafePass.so
RUNTIME_OBJ      := $(BUILD)/qs_runtime.o
RUNTIME_LIB      := $(BUILD)/libqs_runtime.a
SMOKE_BIN        := $(BUILD)/runtime_smoke
TEST_BIN         := $(BUILD)/runtime_test
BASELINE_BIN     := $(BUILD)/baseline_demo
HARDENED_BIN     := $(BUILD)/hardened_demo
BASELINE_SUBDIR  := $(BUILD)/quickSafe-baseline
HARDENED_SUBDIR  := $(BUILD)/quickSafe-hardened
VULC_HEAP_SUBDIR := $(BUILD)/vulnerability_demo_c-hardened
VULC_HEAP_BIN    := $(BUILD)/vulnerability_demo_c_hardened
VULC_THREE_SUBDIR:= $(BUILD)/vulnerability_demo_c-three-hardened
VULC_THREE_BIN   := $(BUILD)/vulnerability_demo_c_three_hardened

# 清理顶层生成的动态链接库/静态库/目标文件/可执行及中间目录,保留日志供审计
clean:
	rm -f $(PASS_SO) $(RUNTIME_OBJ) $(RUNTIME_LIB) $(SMOKE_BIN) $(TEST_BIN) \
	      $(BASELINE_BIN) $(HARDENED_BIN) $(VULC_HEAP_BIN) $(VULC_THREE_BIN)
	rm -rf $(BASELINE_SUBDIR) $(HARDENED_SUBDIR) $(VULC_HEAP_SUBDIR) $(VULC_THREE_SUBDIR)
```

要点:
- 不含任何 `*` 通配符;每个删除目标都是明确的完整路径。
- 不删除 `logs/` 下任何文件,历史时间戳日志全保留供审计。
- 新增项目生成物时,在变量列表中显式登记其路径(与 `config/profiles.sh` 的 profile 保持一致)。

不纳入清理: demo 子模块各自的源内生成物(由各 demo `make clean` 负责),保持顶层 clean 聚焦顶层生成物。

### 4.5 F5 — 可移植性

- `Makefile`: `CXX := clang++` → `CXX ?= clang++`;`LLVM_CONFIG := llvm-config` → `LLVM_CONFIG ?= llvm-config`。允许 env 覆盖。
- `scripts/build_hardened.sh`: `REAL_CC/CXX` 用 `command -v` + env 覆盖,无 `/usr/bin/clang` 硬编码。
- 所有脚本 `ROOT` 由 `BASH_SOURCE` 推导,路径全相对 ROOT。
- README 记录 env 变量(`CC`/`CXX`/`LLVM_CONFIG`)与 docker 用法(归入 F6)。

### 4.6 F6 — 中文 README 操作指南

重写 `README.md` 为中文,结构:

1. 项目简介(定向内存对象隔离 demo 的作用)。
2. 目录结构(各顶层目录职责)。
3. 前置依赖(Clang/LLVM 20、`llvm-config`、GNU make、Linux mmap/mprotect)。
4. **操作指南**: 用户需执行的命令,仅 `make <target>` 或单个脚本调用,无重定向、无复杂链;每条命令配文字解释。
5. 环境变量说明(`CC`/`CXX`/`LLVM_CONFIG` 覆盖默认工具链)。
6. docker 移植说明(拷贝仓库进容器 → 安装依赖 → 执行同一条命令)。
7. 局限性(demo 范围,非通用内存安全系统)。

## 5. 提交顺序

每完成一个小特性即 commit(逐特性提交):

| # | 提交主题 | 范围 |
|---|---------|------|
| 1 | 整理并提交已有未提交改动 | 现有 staged/unstaged 工作(three_samples wrapper + runtime 增强) |
| 2 | `docs/AGENTS`: 补充命令规范 | F1 |
| 3 | `scripts`: 统一加固构建脚本 + profile 注册表 | F3 |
| 4 | `logs`: 时间戳日志 + verify glob 最新 | F2 |
| 5 | `Makefile`: make clean 保留日志、清理生成物 | F4 |
| 6 | `build`: 工具链环境变量化、去硬编码路径 | F5 |
| 7 | `docs/README`: 中文操作指南 | F6 |

提交 #1 不改 demo 源码依赖关系,符合 AGENTS.md 硬约束。

## 6. 硬约束遵守确认

- 不向 `demo/quickSafe/Makefile` 或 `demo/vulnerability_demo_c/Makefile` 添加 pass flag / runtime 库引用 / hardened target。 ✓
- 不在 `demo/*/src/` 引用 `runtime/qs_runtime.h` 或调用 `qs_*` API。 ✓
- 不在顶层 Makefile 枚举 `demo/*/src/*.cpp`。 ✓
- 不直接给 demo 加 `-fpass-plugin`(仍经 `tools/quicksafe/bin` wrapper 透明拦截)。 ✓
- 不引入 demo 对 pass 宏/属性/头/构建变量的依赖。 ✓

## 7. 验证策略

完成全部提交后执行 `make verify`,确认:
- `build.sh` 构建 pass/runtime/baseline/hardened 成功。
- `run_all.sh` 各模式退出码符合预期。
- `verify.sh` 的 `latest_log` glob 能取到时间戳日志并 grep 到关键证据。
- 打印 `VERIFY_OK`。

`make clean` 后确认 `build/` 清空、`logs/` 保留。
