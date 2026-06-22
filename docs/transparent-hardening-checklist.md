# 透明加固接入速查清单

本文说明：当 `demo/` 中放入一个新的普通项目后，如何在不修改该项目源码和构建系统的前提下，对它进行透明加固。

透明加固分为两件事：

1. 指定加固哪个项目。
2. 指定该项目中哪些对象需要加固。

第一件事由外部构建入口决定，第二件事由目标配置文件决定。demo 项目本身不应该知道 pass、runtime、wrapper 或 `-fpass-plugin` 的存在。

## 1. 放入新的 demo 项目

将新的项目放到 `demo/` 下，例如：

```text
demo/new_demo/
```

新项目应当保持普通项目形态：

```text
demo/new_demo/
  Makefile
  src/
  README.md
```

禁止在 `demo/new_demo/Makefile` 中加入 pass 参数、runtime 链接参数、`hardened` 目标或 QuickSafe 专用变量。

禁止在 `demo/new_demo/src/` 中包含 `runtime/qs_runtime.h`，也禁止直接调用 `qs_*` runtime API。

## 2. 确认原始项目可以普通构建

先确认新项目作为普通项目可以独立构建：

```sh
make -C demo/new_demo
```

如果项目支持指定输出目录和输出文件，优先使用项目已有变量。例如：

```sh
make -C demo/new_demo BUILD_DIR="$PWD/build/new_demo-baseline" TARGET="$PWD/build/new_demo_baseline"
```

这一步只验证原始项目，不使用透明加固 wrapper。

## 3. 编写对象级加固配置

为新项目新增目标配置文件，例如：

```text
config/new_demo_targets.json
```

配置文件用于告诉 pass：这个项目中哪些源位置和对象需要加固。

示例：

```json
[
  {
    "file": "src/main.c",
    "line": 90,
    "kind": "heap",
    "name": "target_buf",
    "action": "heap-replace"
  }
]
```

字段含义：

- `file`：相对于被加固 demo 项目的源文件路径。
- `line`：目标对象所在源码行号。
- `kind`：对象类型，例如 `heap` 或 `stack`。
- `name`：目标对象名称，用于日志和匹配说明。
- `action`：加固动作，例如 `heap-replace`。

这个配置只描述“加固哪些对象”，不描述“构建哪个项目”。

## 4. 新增外部透明构建入口

为新项目新增一个外部脚本，例如：

```text
scripts/build_new_demo_wrapper.sh
```

脚本职责是：

1. 构建 LLVM pass。
2. 构建 runtime 静态库。
3. 将 `tools/quicksafe/bin` 放到 `PATH` 最前面。
4. 设置 pass、runtime、目标配置和日志路径。
5. 调用原项目自己的 `Makefile`。

C 项目示例：

```sh
#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

mkdir -p build logs
make pass

REAL_CC="$(command -v clang)"
clang++ -std=c++17 -g -O0 -pthread -c runtime/qs_runtime.cpp -o build/qs_runtime.o
ar rcs build/libqs_runtime.a build/qs_runtime.o

rm -f logs/new_demo-pass.log
rm -rf build/new_demo-hardened
rm -f build/new_demo_hardened

PATH="$ROOT/tools/quicksafe/bin:$PATH" \
QS_REAL_CC="${QS_REAL_CC:-$REAL_CC}" \
QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
QS_TARGET_CONFIG="$ROOT/config/new_demo_targets.json" \
QS_PASS_LOG="$ROOT/logs/new_demo-pass.log" \
  make -C demo/new_demo \
    BUILD_DIR="$ROOT/build/new_demo-hardened" \
    TARGET="$ROOT/build/new_demo_hardened"
```

C++ 项目应使用 `QS_REAL_CXX`，并确保项目构建命令实际调用 `c++`、`g++` 或 `clang++`：

```sh
PATH="$ROOT/tools/quicksafe/bin:$PATH" \
QS_REAL_CXX="${QS_REAL_CXX:-$(command -v clang++)}" \
QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
QS_TARGET_CONFIG="$ROOT/config/new_demo_targets.json" \
QS_PASS_LOG="$ROOT/logs/new_demo-pass.log" \
  make -C demo/new_demo \
    BUILD_DIR="$ROOT/build/new_demo-hardened" \
    TARGET="$ROOT/build/new_demo_hardened"
```

## 5. 透明接入是如何选择项目的

项目选择发生在外部构建入口中：

```sh
make -C demo/new_demo
```

这条命令指定本次加固的是 `demo/new_demo`。

对象选择发生在：

```sh
QS_TARGET_CONFIG="$ROOT/config/new_demo_targets.json"
```

这条配置指定本次加固该项目中的哪些对象。

因此，对于 `demo/` 下多个项目，应当分别准备：

```text
config/project_a_targets.json
scripts/build_project_a_wrapper.sh

config/project_b_targets.json
scripts/build_project_b_wrapper.sh
```

运行哪个外部脚本，就加固哪个项目。

## 6. 执行透明加固构建

运行新建的外部入口：

```sh
scripts/build_new_demo_wrapper.sh
```

这条命令会调用原项目自己的 `Makefile`。原项目看到的仍然是普通编译流程；透明加固由 `PATH` 中提前放置的 compiler wrapper 完成。

## 7. 查看加固日志

pass 日志路径由 `QS_PASS_LOG` 指定，例如：

```text
logs/new_demo-pass.log
```

日志中应当能看到目标对象是否被匹配和重写，例如：

```text
[pass] rewrite heap name=target_buf at src/main.c:90
```

如果目标未匹配，应检查：

- `QS_TARGET_CONFIG` 是否指向正确配置文件。
- `file` 是否是相对于 demo 项目的路径。
- `line` 是否与当前源码一致。
- 项目构建时是否确实编译了该源文件。
- 项目使用的是 C wrapper 还是 C++ wrapper。

## 8. 运行加固前后对比

普通构建产物示例：

```sh
build/new_demo_baseline
```

透明加固产物示例：

```sh
build/new_demo_hardened
```

对比流程：

```sh
build/new_demo_baseline <mode>
build/new_demo_hardened <mode>
```

如果需要保存实验结果：

```sh
mkdir -p logs/new_demo
build/new_demo_baseline <mode> > logs/new_demo/baseline.log 2>&1
build/new_demo_hardened <mode> > logs/new_demo/hardened.log 2>&1
```

`logs/` 是生成目录，不应提交到 git。

## 9. 提交前检查

需要提交的通常是：

```text
config/new_demo_targets.json
scripts/build_new_demo_wrapper.sh
docs/...
```

不应提交：

```text
build/
logs/
demo/new_demo/build/
```

检查命令：

```sh
git status --short --ignored=matching
git check-ignore -v build logs
```

如果新增 demo 项目自身会产生构建目录，也应在对应位置维护 `.gitignore`。

## 10. 当前仓库中的参考实现

quickSafe demo：

```text
config/targets.json
scripts/build_hardened_wrapper.sh
demo/quickSafe/
```

vulnerability_demo_c heap-only demo：

```text
config/vulnerability_demo_c_heap.json
scripts/build_vulnerability_demo_c_heap_wrapper.sh
demo/vulnerability_demo_c/
```

透明 compiler wrapper：

```text
tools/quicksafe/quicksafe-cc
tools/quicksafe/quicksafe-cxx
tools/quicksafe/bin/
```
