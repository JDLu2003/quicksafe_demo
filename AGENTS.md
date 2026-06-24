# AGENTS.md

## Project Goal

This repository implements a custom demo for directed memory object isolation.

The goal is to demonstrate that explicitly selected allocation sites can be routed to an isolated allocator while ordinary heap and stack objects remain on their normal paths. The demo must cover heap objects, stack objects, ordinary objects, target objects, cross-file flows, callback-style access, multiple release paths, and concurrent execution.

## Current Status

- `demo/quickSafe/` is a standalone demo project.
- The demo source code and demo build system are independent from compiler pass and runtime implementation details.
- The demo builds through its own `Makefile`.
- The top-level build currently supports:
  - building the LLVM pass artifact
  - building and running the runtime smoke test
  - building the baseline demo through the demo's own Makefile
  - building the hardened demo through the demo's own Makefile via compiler wrapper interception
  - running baseline and hardened demo modes through the verification scripts
- The current repository directory is initialized as a git repository.

## Important Paths

- `TASKS.md`: original project task description and acceptance goals.
- `README.md`: repository overview and current build instructions.
- `demo/quickSafe/README.md`: standalone demo description, bug modes, and demo-local build instructions.
- `demo/quickSafe/Makefile`: ordinary demo build system. It must stay independent from pass/runtime details.
- `demo/quickSafe/src/`: demo source code.
- `runtime/`: isolated allocator runtime and runtime smoke target.
- `pass/QuickSafePass.cpp`: LLVM pass implementation.
- `config/targets.json`: source-location target configuration for the quickSafe demo.
- `scripts/build.sh`: top-level build script.
- `scripts/build_hardened_wrapper.sh`: transparent hardening build entry point using compiler wrappers.
- `scripts/run_all.sh`: top-level baseline run script.
- `tests/verify.sh`: current verification entry point.
- `docs/test-report.md`: current expected verification evidence.
- `docs/superpowers/specs/`: design notes.
- `docs/superpowers/plans/`: implementation notes.

## Build And Verification

Use:

```sh
make verify
```

or:

```sh
scripts/build.sh
tests/verify.sh
```

Current verification builds the pass, builds and runs the runtime smoke test, builds the baseline demo through `demo/quickSafe/Makefile`, builds the hardened demo by invoking the same demo Makefile through compiler wrappers, and runs baseline and hardened modes.

## Git And Generated Files

- Commit from the repository root.
- Do not commit generated outputs from:
  - `build/`
  - `logs/`
  - `demo/quickSafe/build/`
- Add or maintain `.gitignore` before committing generated build artifacts.

## Hard Requirements For Future Work

- Do not add compiler pass flags to `demo/quickSafe/Makefile`.
- Do not add runtime library references to `demo/quickSafe/Makefile`.
- Do not include `runtime/qs_runtime.h` from files under `demo/quickSafe/src/`.
- Do not call `qs_*` runtime APIs from files under `demo/quickSafe/src/`.
- Do not add `hardened` targets to the demo-local Makefile.
- Do not make the demo source code depend on pass-specific macros, attributes, headers, or build variables.
- Do not implement hardening by directly enumerating `demo/quickSafe/src/*.cpp` in the top-level Makefile.
- Do not implement hardening by adding `-fpass-plugin` directly to the demo build system.

## Intended Direction For Hardening

Hardening should be introduced through the transparent compiler wrapper under `tools/quicksafe/`. The demo project should continue to build as an ordinary project without knowing that instrumentation exists.

## 执行要求

在运行程序时，禁止现场编写和执行任何 shell 脚本，应当将执行命令写入到 Makefile 中，并通过 `make` 命令来执行。禁止直接在命令行中输入编译和运行命令。

在 Makefile 中使用中文对命令进行说明

- 在用户需要执行的命令中，禁止使用任何重定向（`>`、`>>`、`2>&1`、`&>` 等）来保存日志。日志落盘必须由脚本或 Makefile target 内部完成，用户只负责触发执行。
- 禁止在命令行直接输入复杂的 shell 命令（管道串、`&&`/`;` 链、for 循环、命令替换嵌套等）。复杂逻辑必须固化为 `scripts/` 下的脚本或 Makefile target，用户只执行 `make <target>` 或单个脚本调用。

## 中文

使用中文对文档进行说明
