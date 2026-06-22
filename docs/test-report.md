# quickSafe Test Report

## Expected Evidence

- The pass builds successfully.
- The runtime smoke test exits 0.
- The baseline demo builds through `demo/quickSafe/Makefile`.
- Baseline `normal`, `ordinary`, `concurrent`, and `mixed` modes exit 0.
- The hardened demo builds through `demo/quickSafe/Makefile` with compiler wrapper interception.
- `logs/pass.log` contains heap, stack, and free rewrites.
- Hardened `normal`, `ordinary`, `concurrent`, and `mixed` modes exit 0.
- Hardened `heap-overflow`, `stack-overflow`, and `uaf` modes exit with code `111` and log `signal=SIGSEGV`.
- `demo/quickSafe` contains no pass or hardened build references.

## Latest Local Result

Run:

```sh
tests/verify.sh
```

Result should end with:

```text
VERIFY_OK quickSafe transparent wrapper hardening
```
