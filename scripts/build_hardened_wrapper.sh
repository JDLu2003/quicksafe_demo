#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

mkdir -p build logs
make pass

REAL_CXX="$(command -v clang++)"
clang++ -std=c++17 -g -O0 -pthread -c runtime/qs_runtime.cpp -o build/qs_runtime.o
ar rcs build/libqs_runtime.a build/qs_runtime.o

rm -f logs/pass.log
rm -rf build/quickSafe-hardened

PATH="$ROOT/tools/quicksafe/bin:$PATH" \
QS_REAL_CXX="${QS_REAL_CXX:-$REAL_CXX}" \
QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
QS_TARGET_CONFIG="$ROOT/config/targets.json" \
QS_PASS_LOG="$ROOT/logs/pass.log" \
  make -C demo/quickSafe BUILD_DIR="$ROOT/build/quickSafe-hardened" TARGET="$ROOT/build/hardened_demo"
