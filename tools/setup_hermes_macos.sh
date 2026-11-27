#!/usr/bin/env bash
# Clone & build Static Hermes locally for native macOS development/playtesting.
# Uses the same pinned commit and Vita/SHUnit patch as docker/hermes-vita.Dockerfile.
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "$0")/.." && pwd)"
HERMES_COMMIT="4ec7194160be9ba7588ad76c7e817d0b1cd813b8"
HERMES_SRC="${ROOT_DIR}/third_party/hermes"
HERMES_BUILD="${ROOT_DIR}/build/hermes_macos"

if [ ! -d "${HERMES_SRC}" ]; then
    echo "Cloning facebook/hermes (static_h @ ${HERMES_COMMIT})..."
    git clone --depth 1 --branch static_h https://github.com/facebook/hermes.git "${HERMES_SRC}"
    (cd "${HERMES_SRC}" && (git checkout "${HERMES_COMMIT}" || (git fetch --depth 1 origin "${HERMES_COMMIT}" && git checkout FETCH_HEAD)))
    cp "${ROOT_DIR}/src/hermes/vita_compat/OSCompatVita.cpp" "${HERMES_SRC}/lib/Support/OSCompatVita.cpp"
    (cd "${HERMES_SRC}" && git apply "${ROOT_DIR}/src/hermes/vita_compat/hermes-vita.patch")
fi

cmake -S "${HERMES_SRC}" -B "${HERMES_BUILD}" \
    -DCMAKE_BUILD_TYPE=Release \
    -DHERMES_UNICODE_LITE=ON \
    -DHERMES_ENABLE_INTL=OFF \
    -DHERMES_ENABLE_DEBUGGER=OFF \
    -DHERMES_ENABLE_TEST_SUITE=OFF \
    -DHERMES_ENABLE_NAPI=OFF

cmake --build "${HERMES_BUILD}" --target shermes hermesc jsi hermesvm_a -j8
echo "Done! Static Hermes macOS build is ready in ${HERMES_BUILD}"
