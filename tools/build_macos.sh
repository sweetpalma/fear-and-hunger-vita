#!/usr/bin/env bash
# Build native macOS Static Hermes AOT binary.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT_DIR}"

python3 tools/js_compile.py

cmake -B build/macos_sh -DCMAKE_BUILD_TYPE=Release
cmake --build build/macos_sh -j8

echo "Built: build/macos_sh/fear_and_hunger"
