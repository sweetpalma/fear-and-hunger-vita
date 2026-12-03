#!/usr/bin/env bash
# Build native macOS Static Hermes AOT binary.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT_DIR}"

if [ ! -f "build/data/js/plugins.js" ]; then
	echo "ERROR: Prepared game data not found (build/data/js/plugins.js)." >&2
	if [ ! -f "data/game/www/data/System.json" ]; then
		echo "Unpack a legal copy of Fear & Hunger (v1.4.1) into data/game/ so that" >&2
		echo "data/game/www/data/System.json exists, then run:" >&2
		echo "  docker compose run --rm bundle" >&2
	else
		echo "Run the asset bundler first to decrypt and prepare build/data/:" >&2
		echo "  docker compose run --rm bundle" >&2
	fi
	exit 1
fi

python3 tools/js_compile.py

cmake -B build/macos_sh -DCMAKE_BUILD_TYPE=Release
cmake --build build/macos_sh -j8

echo "Built: build/macos_sh/fear_and_hunger"
