# Static Hermes AOT + PS Vita cross-compilation toolchain image
# Build: docker build -f docker/hermes-vita.Dockerfile -t fh-hermes-vita .
FROM vitasdk/vitasdk:latest

ARG HERMES_COMMIT=4ec7194160be9ba7588ad76c7e817d0b1cd813b8

RUN apt-get update && apt-get install -y --no-install-recommends \
        git cmake ninja-build python3 g++ libicu-dev \
    && rm -rf /var/lib/apt/lists/*

# Clone Static Hermes at our pinned commit and apply PS Vita compatibility patches
RUN git clone --depth 1 --branch static_h https://github.com/facebook/hermes.git /tmp/hermes \
    && cd /tmp/hermes \
    && (git checkout ${HERMES_COMMIT} || (git fetch --depth 1 origin ${HERMES_COMMIT} && git checkout FETCH_HEAD))

COPY src/hermes/vita_compat/hermes-vita.patch /tmp/hermes-vita.patch
COPY src/hermes/vita_compat/OSCompatVita.cpp /tmp/hermes/lib/Support/OSCompatVita.cpp
RUN cd /tmp/hermes && git apply /tmp/hermes-vita.patch

# 1. Build host shermes + hermesc + prebuilt internal/extensions bytecode
RUN cmake -S /tmp/hermes -B /tmp/hermes-host -G Ninja \
        -DCMAKE_BUILD_TYPE=Release \
        -DHERMES_UNICODE_LITE=ON \
        -DHERMES_ENABLE_INTL=OFF \
        -DHERMES_ENABLE_DEBUGGER=OFF \
        -DHERMES_ENABLE_TEST_SUITE=OFF \
    && cmake --build /tmp/hermes-host --target shermes hermesc InternalBytecodeInclude ExtensionsBytecodeInclude -j$(nproc)

# 2. Cross-compile libhermesvm_a.a + libjsi.a for PS Vita (non-PIC, full eval compiler)
RUN cmake -S /tmp/hermes -B /tmp/hermes-vita -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE=${VITASDK}/share/vita.toolchain.cmake \
        -DVITA=ON \
        -DCMAKE_BUILD_TYPE=Release \
        -DHERMES_UNICODE_LITE=ON \
        -DHERMES_ENABLE_INTL=OFF \
        -DHERMES_ENABLE_DEBUGGER=OFF \
        -DHERMES_ENABLE_TEST_SUITE=OFF \
        -DHERMES_ENABLE_NAPI=OFF \
        -DHERMES_ENABLE_TOOLS=OFF \
        -DHERMES_IS_MOBILE_BUILD=ON \
        -DHERMES_BUILD_SHARED_JSI=OFF \
        -DHERMES_PREBUILT_INTERNAL_JS_DIR=/tmp/hermes-host/lib/InternalJavaScript \
        -DHERMES_PREBUILT_EXTENSIONS_HBC=/tmp/hermes-host/API/hermes/extensions/ExtensionsBytecode.hbc \
    && cmake --build /tmp/hermes-vita --target jsi hermesvm_a -j$(nproc)

# 3. Install minimal SDK into /opt/hermes-vita and clean build scratch
RUN mkdir -p /opt/hermes-vita/bin /opt/hermes-vita/lib /opt/hermes-vita/include \
    && cp /tmp/hermes-host/bin/shermes /opt/hermes-vita/bin/ \
    && cp /tmp/hermes-vita/lib/libhermesvm_a.a /opt/hermes-vita/lib/ \
    && cp /tmp/hermes-vita/jsi/libjsi.a /opt/hermes-vita/lib/ \
    && cp -r /tmp/hermes/include/hermes /opt/hermes-vita/include/ \
    && cp -r /tmp/hermes/API/hermes /opt/hermes-vita/include/ \
    && cp -r /tmp/hermes/API/jsi/jsi /opt/hermes-vita/include/ \
    && cp -r /tmp/hermes/public/hermes/Public /opt/hermes-vita/include/hermes/ \
    && cp /tmp/hermes-vita/lib/config/libhermesvm-config.h /opt/hermes-vita/include/ \
    && rm -rf /tmp/hermes /tmp/hermes-host /tmp/hermes-vita /tmp/hermes-vita.patch

ENV HERMES_VITA_SDK=/opt/hermes-vita
WORKDIR /work
