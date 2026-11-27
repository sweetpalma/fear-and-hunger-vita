cmake_minimum_required(VERSION 3.16)

if(DEFINED ENV{VITASDK} AND VITA)
    include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
endif()

project(fear_and_hunger_c LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

set(ROOT_DIR "${CMAKE_CURRENT_SOURCE_DIR}/..")

# --- Pure-C yyjson library ---
add_library(yyjson STATIC "${ROOT_DIR}/third_party/yyjson/yyjson.c")
target_include_directories(yyjson PUBLIC "${ROOT_DIR}/third_party/yyjson")
target_compile_options(yyjson PRIVATE -O3)

set(ENGINE_SOURCES
    src/rpg_main.c
    src/rpg_core.c
    src/rpg_managers.c
    src/rpg_objects.c
    src/rpg_sprites.c
    src/rpg_windows.c
    src/rpg_scenes.c
)

add_executable(fear_and_hunger_c ${ENGINE_SOURCES})
target_include_directories(fear_and_hunger_c PRIVATE
    src
    "${ROOT_DIR}/third_party/yyjson"
    "${ROOT_DIR}/third_party/stb"
)
target_link_libraries(fear_and_hunger_c PRIVATE yyjson)

if(VITA)
    set(VITA_APP_NAME "Fear & Hunger C")
    set(VITA_TITLEID  "FNHC00001")
    set(VITA_VERSION  "01.00")

    target_compile_definitions(fear_and_hunger_c PRIVATE PLATFORM_VITA=1 USE_LIBPNG=1)
    target_compile_options(fear_and_hunger_c PRIVATE -O3 -ffunction-sections -fdata-sections -Wall -Wextra -Wno-unused-parameter)
    target_link_options(fear_and_hunger_c PRIVATE -Wl,--gc-sections)

    find_package(SDL2 REQUIRED)
    target_include_directories(fear_and_hunger_c PRIVATE ${SDL2_INCLUDE_DIRS})
    target_link_libraries(fear_and_hunger_c PRIVATE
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
        stdc++
        m
        pthread
    )

    vita_create_self(eboot.bin fear_and_hunger_c UNSAFE)
    vita_create_vpk(FearAndHungerC.vpk ${VITA_TITLEID} eboot.bin
        VERSION ${VITA_VERSION}
        NAME "${VITA_APP_NAME}"
    )
else()
    target_compile_options(fear_and_hunger_c PRIVATE -O2 -Wall -Wextra -Wno-unused-parameter)

    find_path(SDL2_INCLUDE_DIR SDL.h
        HINTS /opt/homebrew/include/SDL2 /usr/local/include/SDL2 /usr/include/SDL2
    )
    find_library(SDL2_LIBRARY SDL2
        HINTS /opt/homebrew/lib /usr/local/lib /usr/lib
    )
    if(NOT SDL2_INCLUDE_DIR OR NOT SDL2_LIBRARY)
        message(FATAL_ERROR "SDL2 not found.")
    endif()

    find_path(PNG_INCLUDE_DIR png.h
        HINTS /opt/homebrew/include /usr/local/include /usr/include
    )
    find_library(PNG_LIBRARY png
        HINTS /opt/homebrew/lib /usr/local/lib /usr/lib
    )
    target_include_directories(fear_and_hunger_c PRIVATE ${SDL2_INCLUDE_DIR})
    if(PNG_INCLUDE_DIR AND PNG_LIBRARY)
        target_compile_definitions(fear_and_hunger_c PRIVATE USE_LIBPNG=1)
        target_include_directories(fear_and_hunger_c PRIVATE ${PNG_INCLUDE_DIR})
        target_link_libraries(fear_and_hunger_c PRIVATE ${SDL2_LIBRARY} ${PNG_LIBRARY} z m pthread)
    else()
        target_link_libraries(fear_and_hunger_c PRIVATE ${SDL2_LIBRARY} m pthread)
    endif()
endif()
