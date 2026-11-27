#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
IMAGE="${VITASDK_IMAGE:-vitasdk/vitasdk:latest}"

echo "Cross-compiling FearAndHunger.vpk using Docker image: $IMAGE"

docker run --rm \
    -v "$ROOT_DIR":/work \
    -w /work \
    "$IMAGE" \
    bash -c '
        set -euo pipefail
        cmake -S . -B build/vita \
            -DVITA=ON \
            -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
            -DCMAKE_BUILD_TYPE=Release
        cmake --build build/vita -j"$(nproc)"
        ls -lh build/vita/FearAndHunger.vpk
    '
