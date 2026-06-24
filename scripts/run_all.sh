#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

mkdir -p logs

# 日志文件名包含时间戳，保留历史供审计
TS="$(date +%Y%m%d-%H%M%S)"

run_ok() {
  local bin="$1"
  local mode="$2"
  local log="logs/$(basename "$bin")-${mode}-${TS}.log"
  "$bin" "$mode" >"$log" 2>&1
  echo "OK $bin $mode -> $log"
}

run_fault() {
  local bin="$1"
  local mode="$2"
  local log="logs/$(basename "$bin")-${mode}-${TS}.log"
  set +e
  "$bin" "$mode" >"$log" 2>&1
  local status=$?
  set -e
  if [[ "$status" != "111" ]]; then
    echo "FAIL expected exit 111 for $bin $mode, got $status" >&2
    cat "$log" >&2
    exit 1
  fi
  echo "FAULT_OK $bin $mode -> $log"
}

run_ok build/baseline_demo normal
run_ok build/baseline_demo ordinary
run_ok build/baseline_demo concurrent
run_ok build/baseline_demo mixed

run_ok build/hardened_demo normal
run_ok build/hardened_demo ordinary
run_ok build/hardened_demo concurrent
run_ok build/hardened_demo mixed

run_fault build/hardened_demo heap-overflow
run_fault build/hardened_demo stack-overflow
run_fault build/hardened_demo uaf
