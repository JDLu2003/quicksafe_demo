# Directed Object Isolation Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Build a runnable directed object isolation demo that satisfies `TASKS.md` for the custom project scope.

**Architecture:** Implement a guard-page runtime, a multi-source C++ demo, and an LLVM 20 pass that rewrites configured source locations. Scripts build baseline and hardened variants and collect logs for each required scenario.

**Tech Stack:** C++17, LLVM 20 New Pass Manager, Clang, LLD, pthreads, `mmap`, `mprotect`, shell scripts.

## Global Constraints

- Only support the custom demo in this repository.
- Use source-location based target matching from `config/targets.json`.
- Preserve ordinary heap and ordinary stack behavior.
- Use guard pages and post-free `PROT_NONE` for target object containment.
- Produce pass logs and runtime logs.
- Keep scripts reproducible from a clean checkout.

---

### Task 1: Runtime Allocator

**Files:**
- Create: `runtime/qs_runtime.h`
- Create: `runtime/qs_runtime.cpp`

**Interfaces:**
- Produces: `extern "C" void *qs_isolated_malloc(size_t size)`
- Produces: `extern "C" void qs_isolated_free(void *ptr)`
- Produces: `extern "C" void qs_free(void *ptr)`
- Produces: `extern "C" int qs_is_isolated(void *ptr)`
- Produces: `extern "C" size_t qs_page_size()`

- [ ] Add tests that allocate, query, free, double-free, and ordinary-free through `qs_free`.
- [ ] Implement page-aligned guard allocation with metadata protected by a mutex.
- [ ] Verify the runtime test exits 0 and logs allocation/free paths.

### Task 2: Multi-File Demo

**Files:**
- Create: `demo/quickSafe/src/common.h`
- Create: `demo/quickSafe/src/logger.cpp`
- Create: `demo/quickSafe/src/heap_case.cpp`
- Create: `demo/quickSafe/src/stack_case.cpp`
- Create: `demo/quickSafe/src/context.cpp`
- Create: `demo/quickSafe/src/trigger.cpp`
- Create: `demo/quickSafe/src/worker.cpp`
- Create: `demo/quickSafe/src/main.cpp`

**Interfaces:**
- Produces: `HeapBundle create_heap_bundle()`
- Produces: `void free_heap_bundle(HeapBundle *, bool alternate_path)`
- Produces: `void run_stack_case(const char *mode)`
- Produces: `void trigger_heap_overflow(char *ptr, size_t span)`
- Produces: `void trigger_stack_overflow(char *ptr, size_t span)`
- Produces: `void trigger_uaf(char *ptr)`
- Produces: `void run_concurrent_case(int threads)`

- [ ] Add baseline tests for `ordinary`, `normal`, `mixed`, and `concurrent`.
- [ ] Implement target and ordinary object paths across modules and callbacks.
- [ ] Verify baseline non-faulting modes exit 0.

### Task 3: LLVM Pass

**Files:**
- Create: `pass/QuickSafePass.cpp`
- Create: `config/targets.json`

**Interfaces:**
- Consumes runtime symbols from Task 1.
- Consumes source locations from Task 2.
- Produces LLVM pass plugin name `quick-safe-pass`.

- [ ] Add build script check that the pass plugin compiles.
- [ ] Implement config parsing, DebugInfo matching, heap replacement, stack promotion, and pass logs.
- [ ] Verify hardened build logs contain heap and stack rewrites.

### Task 4: Build, Run, and Verification Scripts

**Files:**
- Create: `Makefile`
- Create: `scripts/build.sh`
- Create: `scripts/run_all.sh`
- Create: `tests/runtime_smoke.cpp`
- Create: `tests/verify.sh`

**Interfaces:**
- Produces: `build/baseline_demo`
- Produces: `logs/pass.log`
- Produces: `logs/*.log`

- [ ] Build baseline binary through the demo Makefile.
- [ ] Run non-faulting modes and require exit 0.
- [ ] Run faulting modes and require SIGSEGV handler exit code 111.
- [ ] Check logs for isolated and ordinary allocation evidence.

### Task 5: User Documentation

**Files:**
- Create: `README.md`
- Create: `docs/test-report.md`

**Interfaces:**
- Consumes verification output from Task 4.
- Produces concise build, run, result interpretation, and known limitation docs.

- [ ] Document prerequisites and one-command verification.
- [ ] Document every demo mode and expected result.
- [ ] Record the latest local verification results.
