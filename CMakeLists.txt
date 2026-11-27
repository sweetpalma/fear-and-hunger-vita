cmake_minimum_required(VERSION 3.16)

if(DEFINED ENV{VITASDK} AND VITA)
    include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
endif()

project(fear_and_hunger_vita C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- QuickJS (core engine only, no POSIX libc shell dependencies) ---
add_library(qjs STATIC
    third_party/quickjs/quickjs.c
    third_party/quickjs/dtoa.c
    third_party/quickjs/libregexp.c
    third_party/quickjs/libunicode.c
)
target_include_directories(qjs PUBLIC third_party/quickjs)
target_compile_definitions(qjs PRIVATE
    _GNU_SOURCE
    CONFIG_VERSION="2025-ng"
)
if(VITA)
    target_compile_definitions(qjs PRIVATE __vita__)
endif()

# --- stb_vorbis (compiled as C to avoid C++ warnings) ---
add_library(stb_vorbis STATIC third_party/stb/stb_vorbis.c)
target_include_directories(stb_vorbis PUBLIC third_party/stb)
target_compile_options(stb_vorbis PRIVATE -w)

# --- Main runtime ---
set(APP_SOURCES
    src/main.cpp
    src/platform.cpp
    src/canvas2d.cpp
    src/renderer.cpp
    src/audio.cpp
    src/js_runtime.cpp
)

add_executable(fear_and_hunger ${APP_SOURCES})
target_include_directories(fear_and_hunger PRIVATE
    src
    third_party/quickjs
    third_party/stb
)
target_link_libraries(fear_and_hunger PRIVATE qjs stb_vorbis)

if(VITA)
    set(VITA_APP_NAME "Fear & Hunger")
    set(VITA_TITLEID  "FNHV00001")
    set(VITA_VERSION  "01.00")

    target_compile_definitions(fear_and_hunger PRIVATE PLATFORM_VITA=1 USE_LIBPNG=1)
    target_compile_options(fear_and_hunger PRIVATE -ffunction-sections -fdata-sections)
    target_link_options(fear_and_hunger PRIVATE -Wl,--gc-sections)
    find_package(SDL2 REQUIRED)
    target_include_directories(fear_and_hunger PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(fear_and_hunger PRIVATE
        ${SDL2_LIBRARIES}
        png
        z
        vitaGL
        vitashark
        SceShaccCgExt
        taihen_stub
        SceDisplay_stub
        SceGxm_stub
        SceSysmodule_stub
        SceCtrl_stub
        SceTouch_stub
        SceAudio_stub
        ScePower_stub
        SceCommonDialog_stub
        SceAppMgr_stub
        m
        pthread
    )

    vita_create_self(eboot.bin fear_and_hunger UNSAFE)
    vita_create_vpk(FearAndHunger.vpk ${VITA_TITLEID} eboot.bin
        VERSION ${VITA_VERSION}
        NAME "${VITA_APP_NAME}"
        FILE src/shim/bootstrap.js bootstrap.js
    )
else()
    # macOS / Linux desktop build
    find_path(SDL2_INCLUDE_DIR SDL.h
        HINTS /opt/homebrew/include/SDL2 /usr/local/include/SDL2 /usr/include/SDL2
    )
    find_library(SDL2_LIBRARY SDL2
        HINTS /opt/homebrew/lib /usr/local/lib /usr/lib
    )
    if(NOT SDL2_INCLUDE_DIR OR NOT SDL2_LIBRARY)
        message(FATAL_ERROR "SDL2 not found. Install via brew install sdl2.")
    endif()
    find_path(PNG_INCLUDE_DIR png.h
        HINTS /opt/homebrew/include /usr/local/include /usr/include
    )
    find_library(PNG_LIBRARY png
        HINTS /opt/homebrew/lib /usr/local/lib /usr/lib
    )
    target_include_directories(fear_and_hunger PRIVATE ${SDL2_INCLUDE_DIR})
    if(PNG_INCLUDE_DIR AND PNG_LIBRARY)
        target_compile_definitions(fear_and_hunger PRIVATE USE_LIBPNG=1)
        target_include_directories(fear_and_hunger PRIVATE ${PNG_INCLUDE_DIR})
        target_link_libraries(fear_and_hunger PRIVATE ${SDL2_LIBRARY} ${PNG_LIBRARY} z m pthread)
    else()
        target_link_libraries(fear_and_hunger PRIVATE ${SDL2_LIBRARY} m pthread)
    endif()
endif()
