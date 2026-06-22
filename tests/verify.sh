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

echo "VERIFY_OK quickSafe demo baseline and pass/runtime build artifacts"
