# quickSafe 定向内存对象隔离 Demo

本仓库实现定向内存对象隔离的原型：将显式选定的分配点路由到带 guard page 的隔离分配器，普通堆/栈对象保持原路径。demo 覆盖堆对象、栈对象、普通对象、目标对象、跨文件流、回调式访问、多释放路径与并发执行。

## 目录结构

- `demo/quickSafe/`：自包含 C++ demo（子模块，有自己的 Makefile 与源码）。
- `demo/vulnerability_demo_c/`：自包含 C demo（子模块）。
- `runtime/`：guard page 隔离分配器与统一 free 包装。
- `pass/`：LLVM 20 New Pass Manager 插件。
- `config/`：目标配置 JSON 与加固 profile 注册表。
- `scripts/`：顶层构建与运行脚本。
- `tools/quicksafe/`：透明编译器 wrapper（拦截 clang/clang++ 注入 pass）。
- `tests/`：smoke 与验收脚本。
- `docs/`：设计、计划与测试报告。
- `logs/`：生成的 pass 与 runtime 日志（时间戳命名，`make clean` 不删除）。

## 前置依赖

- Clang/LLVM 20
- `llvm-config`
- GNU make
- 支持 `mmap` 与 `mprotect` 的 Linux 环境

## 操作指南

以下命令均在仓库根目录执行。命令均为单一 `make` target 或单个脚本调用，不含重定向与复杂 shell 链。

### 一键构建并验收

```sh
make verify
```
解释：构建 pass、runtime 自测、baseline demo、hardened demo，运行全部模式并校验关键证据。成功时打印 `VERIFY_OK`。

### 仅构建（不运行）

```sh
make all
```
解释：构建 pass、runtime smoke、baseline、hardened 四项产物到 `build/`。

### 单独构建加固版 demo

```sh
make hardened
```
解释：调用 `scripts/build_hardened.sh config/targets.json`，经透明编译器 wrapper 加固 quickSafe demo，产物为 `build/hardened_demo`，日志为 `logs/pass-<时间戳>.log`。

### 加固其他项目（以配置 JSON 路径为唯一输入）

```sh
scripts/build_hardened.sh config/vulnerability_demo_c_heap.json
```
解释：以配置 JSON 路径为输入，`config/profiles.sh` 注册表自动查找对应 demo 目录、target、日志名；新增项目只需在注册表加一条条目。

### 运行全部模式

```sh
make run-all
```
解释：运行 baseline 与 hardened 各模式，正常模式期望 exit 0，故障模式期望 exit 111；日志写入 `logs/<bin>-<mode>-<时间戳>.log`。

### 清理生成物（保留日志）

```sh
make clean
```
解释：精细化删除 `build/` 下登记的动态链接库、静态库、目标文件、可执行与中间目录；不删除 `logs/` 下任何日志，历史日志保留供审计。

## 环境变量覆盖

默认工具链为 `clang++` 与 `llvm-config`，可通过环境变量覆盖：

```sh
CXX=/path/to/clang++ LLVM_CONFIG=/path/to/llvm-config make pass
```
解释：用于工具链不在默认 PATH 或需指定版本的场景。

## docker 移植

1. 将本仓库拷贝进容器。
2. 安装 Clang/LLVM 20、make。
3. 在仓库根目录执行 `make verify`。

脚本内所有路径均相对仓库根目录（`ROOT` 由 `BASH_SOURCE` 推导），无硬编码绝对路径，可直接在容器内运行。

## 局限性

这是 demo 范围的原型。LLVM pass 处理 `demo/quickSafe/` 中的受控源码形态，不是通用 C/C++ 源码修复工具或全程序内存安全系统。
