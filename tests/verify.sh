#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

# 取指定前缀的最新时间戳日志（不依赖固定文件名）
latest_log() {
  ls -t "$1"-*.log 2>/dev/null | head -1
}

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

require_log "rewrite heap name=target_heap" "$(latest_log logs/pass)"
require_log "rewrite stack name=target_stack" "$(latest_log logs/pass)"
require_log "rewrite free" "$(latest_log logs/pass)"
require_log "alloc isolated" "$(latest_log logs/hardened_demo-normal)"
require_log "free ordinary" "$(latest_log logs/hardened_demo-normal)"
require_log "signal=SIGSEGV" "$(latest_log logs/hardened_demo-heap-overflow)"
require_log "signal=SIGSEGV" "$(latest_log logs/hardened_demo-stack-overflow)"
require_log "signal=SIGSEGV" "$(latest_log logs/hardened_demo-uaf)"
require_log "concurrent-complete" "$(latest_log logs/hardened_demo-concurrent)"

echo "VERIFY_OK quickSafe transparent wrapper hardening"
