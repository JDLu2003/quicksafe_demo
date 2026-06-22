# LLVM 16 in-tree integration skeleton

This directory holds the placeholder layout for integrating QuickSafe as
an in-tree LLVM transform, reserved for the transparent compiler entry
point described in `AGENTS.md` (a compiler wrapper or in-tree compiler
integration rather than a demo-local `-fpass-plugin` flag).

Layout:

- `llvm/include/llvm/Transforms/QuickSafe/`: in-tree pass header location.
- `llvm/lib/Transforms/QuickSafe/`: in-tree pass implementation location.
- `patches/`: patches against an LLVM 16 source tree.

The out-of-tree plugin in `pass/QuickSafePass.cpp` is the current
implementation; this skeleton is intentionally empty until the in-tree
integration is wired up.
