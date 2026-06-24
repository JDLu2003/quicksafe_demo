#!/usr/bin/env bash
set -euo pipefail

# 统一加固构建脚本
# 用法: scripts/build_hardened.sh <config-path>
# <config-path> 为配置 JSON 路径，相对 ROOT（如 config/targets.json）。
# 该路径为唯一必填输入，其余参数由 config/profiles.sh 注册表查找。

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

if [[ $# -ne 1 ]]; then
  echo "用法: $0 <config-path>" >&2
  exit 2
fi

CONFIG_PATH="$1"
if [[ ! -f "$CONFIG_PATH" ]]; then
  echo "配置文件不存在: $CONFIG_PATH" >&2
  exit 2
fi

source config/profiles.sh
lookup_profile "$CONFIG_PATH"

mkdir -p build logs
if [[ "$LOG_NAME" == */* ]]; then
  mkdir -p "logs/$(dirname "$LOG_NAME")"
fi

make pass

# 编译 runtime 为静态库
clang++ -std=c++17 -g -O0 -pthread -c runtime/qs_runtime.cpp -o build/qs_runtime.o
ar rcs build/libqs_runtime.a build/qs_runtime.o

# 日志文件名包含时间戳，保留历史供审计
TS="$(date +%Y%m%d-%H%M%S)"
PASS_LOG="logs/${LOG_NAME}-${TS}.log"

rm -rf "$BUILD_SUBDIR" "$TARGET"

if [[ "$LANG_KIND" == "c" ]]; then
  REAL_CC="${QS_REAL_CC:-$(command -v clang)}"
  PATH="$ROOT/tools/quicksafe/bin:$PATH" \
  QS_REAL_CC="$REAL_CC" \
  QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
  QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
  QS_TARGET_CONFIG="$ROOT/$CONFIG_PATH" \
  QS_PASS_LOG="$ROOT/$PASS_LOG" \
    make -C "$DEMO_DIR" BUILD_DIR="$ROOT/$BUILD_SUBDIR" TARGET="$ROOT/$TARGET"
else
  REAL_CXX="${QS_REAL_CXX:-$(command -v clang++)}"
  PATH="$ROOT/tools/quicksafe/bin:$PATH" \
  QS_REAL_CXX="$REAL_CXX" \
  QS_PASS_PLUGIN="$ROOT/build/QuickSafePass.so" \
  QS_RUNTIME_LIB="$ROOT/build/libqs_runtime.a" \
  QS_TARGET_CONFIG="$ROOT/$CONFIG_PATH" \
  QS_PASS_LOG="$ROOT/$PASS_LOG" \
    make -C "$DEMO_DIR" BUILD_DIR="$ROOT/$BUILD_SUBDIR" TARGET="$ROOT/$TARGET"
fi

echo "OK $TARGET (日志: $PASS_LOG)"
