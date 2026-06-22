# quickSafe Demo Repository

This repository implements the custom directed memory object isolation prototype described in `TASKS.md`.

The repository can contain multiple sub-demos under `demo/`. The implemented sub-demo is `demo/quickSafe/`, which contains its own source code, bug description, and build file. The sub-demo is intentionally independent from the compiler pass and runtime; top-level scripts apply hardening from outside the demo.

## Layout

- `demo/quickSafe/`: self-contained demo project.
- `runtime/`: guard-page isolated allocator and unified free wrapper.
- `pass/`: LLVM 20 New Pass Manager plugin.
- `config/targets.json`: source-location target list for the quickSafe demo.
- `scripts/`: top-level build and run scripts.
- `tests/`: smoke and verification scripts.
- `docs/`: design, implementation plan, and test report.
- `logs/`: generated pass and runtime logs.

## Prerequisites

- Clang/LLVM 20
- `llvm-config`
- GNU make
- pthread-capable Linux environment with `mmap` and `mprotect`

## Build and Verify

```sh
scripts/build.sh
tests/verify.sh
```

The verification script builds the pass, runtime smoke test, baseline demo, and hardened demo. The baseline build invokes the sub-demo's ordinary `Makefile`. The hardened build also invokes the same demo `Makefile`, but with `tools/quicksafe/bin` prepended to `PATH` so compiler calls are transparently intercepted by the wrapper.

## Manual Runs

```sh
build/baseline_demo normal
build/hardened_demo normal
build/hardened_demo heap-overflow
build/hardened_demo stack-overflow
build/hardened_demo uaf
```

## Important Limitations

This is a demo-scoped prototype. The LLVM pass handles controlled source shapes in `demo/quickSafe/`; it is not a general C/C++ source repair tool or whole-program memory safety system.
