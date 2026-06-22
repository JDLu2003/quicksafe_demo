# Directed Object Isolation Demo Design

## Goal

Build a runnable custom C/C++ demo that demonstrates directed object isolation for explicitly marked allocation sites. The system protects only configured demo objects, leaves ordinary heap and stack objects on their original paths, and provides logs that connect compile-time rewriting with runtime allocator behavior.

## Scope

This project is intentionally demo-scoped. It supports source-location based rewriting in the included demo, not automatic adaptation of large projects, STL internals, fuzzing, MTE, or whole-program memory safety.

## Architecture

The prototype has four cooperating parts:

- `runtime/`: a guard-page allocator built with `mmap`, `mprotect`, and `std::mutex`. It returns page-isolated objects, keeps metadata, protects freed objects, and exposes a unified `qs_free` wrapper.
- `demo/`: a multi-file C++ program with target heap objects, ordinary heap objects, target stack objects, ordinary stack objects, indirect callbacks, context passing, multiple release paths, and pthread concurrency.
- `pass/`: an LLVM 20 New Pass Manager plugin. It reads `config/targets.json`, matches allocation instructions by DebugInfo file and line, rewrites target heap allocations to `qs_isolated_malloc`, promotes target stack allocas to isolated allocations, and emits pass logs.
- `scripts/`: reproducible build and run scripts for baseline and hardened binaries, plus a validation script that checks expected logs and faulting scenarios.

## Runtime Behavior

Each isolated allocation maps a private memory range:

1. left guard page with `PROT_NONE`
2. one or more object pages with `PROT_READ | PROT_WRITE`
3. right guard page with `PROT_NONE`

Metadata records the user pointer, requested size, accessible span, owning thread, and freed state. `qs_isolated_free` marks object pages `PROT_NONE` but does not unmap them, making UAF access fault reliably. `qs_free` dispatches isolated pointers to `qs_isolated_free` and other pointers to `free`.

## Demo Modes

The hardened binary supports:

- `normal`: create, pass, access, and free ordinary and isolated objects.
- `heap-overflow`: write continuously past a target heap object into a guard page.
- `stack-overflow`: write continuously past a promoted stack object into a guard page.
- `uaf`: free a target isolated object and access it again.
- `ordinary`: exercise only ordinary heap and stack objects.
- `concurrent`: multiple threads allocate, access, and release mixed objects.
- `mixed`: run normal, ordinary, and concurrent non-faulting paths together.

Faulting modes are successful when the process exits from `SIGSEGV` after runtime logs show the object came from the isolated allocator.

## LLVM Pass Matching

The pass reads target entries with these fields:

- `file`: basename or path suffix
- `line`: source line from DebugInfo
- `kind`: `heap` or `stack`
- `name`: log label
- `action`: `heap-replace` or `stack-promote`

Heap rewriting replaces matched `malloc` calls with `qs_isolated_malloc`. Stack promotion replaces matched `alloca` uses with `qs_isolated_malloc`, inserts `qs_isolated_free` before returns in the function, and leaves ordinary allocas untouched.

## Verification

Verification is based on current-state evidence:

- build logs prove the pass compiled and ran
- pass logs prove target source locations were matched and rewritten
- runtime logs prove target objects entered isolated ranges and ordinary objects did not
- non-faulting modes exit 0
- overflow and UAF modes exit with the demo SIGSEGV handler code
- concurrent mode completes with allocator metadata intact

## Limitations

The pass handles the demo's controlled IR shapes only. Stack promotion assumes a simple function with return instructions inside the same function, no escaping cleanup complexity, and no C++ exceptions. Page-sized demo objects are used for faulting scenarios so continuous overflow reaches the guard page deterministically.
