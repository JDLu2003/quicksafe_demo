# AGENTS.md

## 项目产出

`make build` 在 `build/` 下产出三个文件（仅当前机器架构，不支持交叉编译）：

- `QuickSafePass.so` — LLVM Pass 插件，编译期被 `clang`/`clang++` 通过 `-fpass-plugin=` 加载，按配置的"文件:行号"重写目标 `malloc`/`alloca`/`free` 为 `qs_*` 调用
- `libqs_runtime.a` — 隔离分配器静态库（C++ 实现），链接期提供 `qs_isolated_malloc_mode`/`qs_free`/`qs_isolated_free`，运行期以保护页隔离目标对象
- `example.json` — 示例目标配置，供 `tests/test.c` 使用

根项目仅产出这三个文件，不涉及 demo 的编译、运行或验证。

## 命令

```sh
make build              # 产出三个文件到 build/
cd tests && make all    # 编译 test.c（注入 Pass + 链接 Runtime），依赖 build/ 已存在
cd tests && make run    # 运行并校验 Pass 重写日志（heap/stack/free）和退出码
make clean              # 删除 build/
```

**顺序约束**：`make build` 必须先于 `tests/make all`，测试依赖 `build/` 下的三个产出。

## 关键约束（容易踩坑）

- **`tests/Makefile` 中 `CC := clang` 是硬编码**，不能用 `gcc`/`cc`（不支持 `-fpass-plugin`）。不要改成 `?=`，否则会被环境变量 `CC=cc` 覆盖为 GCC 导致编译失败
- **链接 Runtime 必须加 `-lstdc++ -lpthread`**：Runtime 是 C++ 实现（用 STL/pthread），即使是 C 源程序也需要这两个库
- **`-g` 和 `-Xclang -disable-O0-optnone` 缺一不可**：Pass 依赖 `DebugLoc` 提取文件名:行号匹配配置；`-O0` 默认会给函数加 `optnone` 属性导致 Pass 不运行
- **`example.json` 中的行号与 `tests/test.c` 硬绑定**：行 6 = heap malloc，行 9 = stack alloca。改 `test.c` 行号时必须同步改根 `Makefile` 中 `printf` 生成 `example.json` 的部分
- **LLVM 版本必须匹配**：Pass 用 `llvm-config` 指定的 LLVM 20 构建，使用产出的 `clang` 必须是同一大版本，否则 `dlopen` 插件会因 API 版本不符失败

## 外部项目使用方式

```sh
QS_TARGET_CONFIG=<配置.json> \
clang -g -O0 -fpass-plugin=<QuickSafePass.so> -Xclang -disable-O0-optnone \
  <源文件> -o <输出> <libqs_runtime.a> -lstdc++ -lpthread
```

配置 JSON 字段和完整说明见 `README.md`。

## 目录边界

- `pass/`、`runtime/`、`tests/`：根项目核心代码
- `demo/quickSafe/`、`demo/vulnerability_demo_c/`：git 子模块，独立管理自身构建和运行逻辑，根项目不干预
- `docs/`：gitignore，不入库
- `build/`、`logs/`：生成产物，gitignore

## 执行要求

- 禁止现场编写和执行 shell 脚本，执行命令必须写入 Makefile，通过 `make` 触发
- 禁止在命令行直接输入编译/运行命令或复杂 shell（管道串、`&&`/`;` 链、for 循环等），固化为 Makefile target
- 禁止用户命令中使用重定向（`>`、`>>`、`2>&1`、`&>`）保存日志，日志落盘由 Makefile target 内部完成
- Makefile 中使用中文注释说明命令

## 文档语言

使用中文。
