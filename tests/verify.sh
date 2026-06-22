#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

scripts/build.sh
scripts/run_all.sh

if grep -R -n "fpass-plugin\\|hardened" demo/quickSafe; then
  echo "FAIL demo must not reference pass or hardened build paths" >&2
  exit 1
fi

require_log() {
  local pattern="$1"
  local file="$2"
  if ! grep -Fq "$pattern" "$file"; then
    echo "FAIL missing pattern '$pattern' in $file" >&2
    cat "$file" >&2
    exit 1
  fi
}

require_log "rewrite heap name=target_heap" logs/pass.log
require_log "rewrite stack name=target_stack" logs/pass.log
require_log "rewrite free" logs/pass.log
require_log "alloc isolated" logs/hardened_demo-normal.log
require_log "free ordinary" logs/hardened_demo-normal.log
require_log "signal=SIGSEGV" logs/hardened_demo-heap-overflow.log
require_log "signal=SIGSEGV" logs/hardened_demo-stack-overflow.log
require_log "signal=SIGSEGV" logs/hardened_demo-uaf.log
require_log "concurrent-complete" logs/hardened_demo-concurrent.log

echo "VERIFY_OK quickSafe transparent wrapper hardening"
