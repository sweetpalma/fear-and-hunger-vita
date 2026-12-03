#!/usr/bin/env bash
# Build the PS Vita VPK via Static Hermes AOT (runs inside the hermes-vita image).
#
# Every argument is forwarded to tools/js_compile.py, so the shim's build-time
# flags can be set from the compose command line:
#
#   docker compose run --rm vita                       # release build
#   docker compose run --rm vita --debug               # profiling build
#   docker compose run --rm vita --config frameCap=30  # override one MV.config key
#
# docker-compose.yml wires this up as an ENTRYPOINT rather than a `command`,
# because `docker compose run SERVICE ARGS...` replaces `command` instead of
# appending to it.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT_DIR}"

if [ ! -f "build/data/js/plugins.js" ]; then
	echo "ERROR: Prepared game data not found (build/data/js/plugins.js)." >&2
	if [ ! -f "data/game/www/data/System.json" ]; then
		echo "Unpack a legal copy of Fear & Hunger (v1.4.1) into data/game/ so that" >&2
		echo "data/game/www/data/System.json exists, then run:" >&2
		echo "  docker compose run --rm bundle" >&2
		echo "  docker compose run --rm vita" >&2
	else
		echo "Run the asset bundler first to decrypt and prepare build/data/ and build/game.pak:" >&2
		echo "  docker compose run --rm bundle" >&2
	fi
	exit 1
fi

python3 tools/js_compile.py "$@"

cmake -B build/vita \
	-DCMAKE_TOOLCHAIN_FILE="${VITASDK}/share/vita.toolchain.cmake" \
	-DVITA=ON \
	-DCMAKE_BUILD_TYPE=Release
cmake --build build/vita -j"$(nproc)"

cp build/vita/funger.vpk build/funger.vpk
ls -lh build/funger.vpk
