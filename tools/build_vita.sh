#!/usr/bin/env bash
# Build the PS Vita VPK via Static Hermes AOT (runs inside the hermes-vita image).
#
# Every argument is forwarded to tools/js_compile.py, so the shim's build-time
# flags can be set from the compose command line:
#
#   docker compose run --rm vita                       # release build
#   docker compose run --rm vita --debug               # profiling build
#   docker compose run --rm vita --flag frameCap=60    # override one FH.flag
#
# docker-compose.yml wires this up as an ENTRYPOINT rather than a `command`,
# because `docker compose run SERVICE ARGS...` replaces `command` instead of
# appending to it.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
cd "${ROOT_DIR}"

python3 tools/js_compile.py "$@"

cmake -B build/vita \
    -DCMAKE_TOOLCHAIN_FILE="${VITASDK}/share/vita.toolchain.cmake" \
    -DVITA=ON \
    -DCMAKE_BUILD_TYPE=Release
cmake --build build/vita -j"$(nproc)"

cp build/vita/funger.vpk build/funger.vpk
ls -lh build/funger.vpk
