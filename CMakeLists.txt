cmake_minimum_required(VERSION 3.16)

if(DEFINED ENV{VITASDK} AND VITA)
	include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)
endif()

project(fear_and_hunger_vita C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- Locate Static Hermes SDK ---
set(HERMES_SDK_DIR "" CACHE PATH "Path to installed Static Hermes SDK (e.g. /opt/hermes-vita)")
if(NOT HERMES_SDK_DIR AND DEFINED ENV{HERMES_VITA_SDK} AND VITA AND EXISTS "$ENV{HERMES_VITA_SDK}/lib/libhermesvm_a.a")
	set(HERMES_SDK_DIR "$ENV{HERMES_VITA_SDK}")
endif()

if(HERMES_SDK_DIR AND EXISTS "${HERMES_SDK_DIR}/lib/libhermesvm_a.a")
	set(HERMES_INCLUDE_DIRS "${HERMES_SDK_DIR}/include")
	set(HERMES_VM_LIB "${HERMES_SDK_DIR}/lib/libhermesvm_a.a")
	set(HERMES_JSI_LIB "${HERMES_SDK_DIR}/lib/libjsi.a")
	set(HERMES_BOOST_CONTEXT_LIB "")
else()
	if(VITA)
		set(HERMES_BUILD_DIR "${CMAKE_SOURCE_DIR}/build/hermes_vita" CACHE PATH "Path to Hermes build directory")
	else()
		set(HERMES_BUILD_DIR "${CMAKE_SOURCE_DIR}/build/hermes_macos" CACHE PATH "Path to Hermes build directory")
	endif()
	set(HERMES_INCLUDE_DIRS
		"${CMAKE_SOURCE_DIR}/build/hermes_src/include"
		"${CMAKE_SOURCE_DIR}/build/hermes_src/API"
		"${CMAKE_SOURCE_DIR}/build/hermes_src/API/jsi"
		"${CMAKE_SOURCE_DIR}/build/hermes_src/public"
		"${HERMES_BUILD_DIR}/lib/config"
	)
	set(HERMES_VM_LIB "${HERMES_BUILD_DIR}/lib/libhermesvm_a.a")
	set(HERMES_JSI_LIB "${HERMES_BUILD_DIR}/jsi/libjsi.a")
	set(HERMES_BOOST_CONTEXT_LIB "${HERMES_BUILD_DIR}/external/boost/boost_1_86_0/libs/context/libboost_context.a")
endif()

# --- Optimisation levels ---
# vita.toolchain.cmake sets CMAKE_C[XX]_FLAGS_RELEASE to "-O3 -DNDEBUG", and
# target_compile_options() appends *after* those, so an explicit -O2 here silently downgrades
# the whole target. These are split because the two bodies of code want different trade-offs:
#
#  - MV_OPT_NATIVE  the hand-written C++ (renderer, Canvas2D LZ4 decode, tilemap, mixer) is
#                   tight pixel/sample loops that benefit from -O3.
#  - MV_OPT_AOT     the 55 shermes-generated units are mostly calls into the VM, where -O3
#                   mainly inflates code size; a Cortex-A9 has only a 32 KB I-cache, so -O2
#                   is the safer default. Worth A/B-ing on device.
set(MV_OPT_NATIVE "-O3" CACHE STRING "Optimisation level for the native C++ runtime")
set(MV_OPT_AOT    "-O2" CACHE STRING "Optimisation level for the shermes-generated AOT units")

# The VitaSDK compiler already defaults to the right CPU target for the Vita
# (-march=armv7-a+simd -mtune=cortex-a9 -mfpu=neon -mfloat-abi=hard), so there is nothing to
# add there -- but it also defaults to -mthumb. Thumb-2 is ~30% denser, which matters on a
# Cortex-A9 with a 32 KB I-cache, and is usually within a few percent of ARM mode; ARM mode
# can still win on compute-heavy code. Exposed as a knob to measure on device rather than
# guess: cmake -DMV_ARM_MODE=ON.
option(MV_ARM_MODE "Compile for ARM mode instead of the toolchain default Thumb-2" OFF)
if(MV_ARM_MODE AND VITA)
	add_compile_options(-marm)
endif()

# --- AOT-compiled JS units (bootstrap + RPG Maker MV core + 46 plugins) ---
set(AOT_JS_DIR "${CMAKE_SOURCE_DIR}/build/aot" CACHE PATH "Path to shermes-generated AOT C sources")
include("${AOT_JS_DIR}/aot_sources.cmake")
add_library(aot_js STATIC ${AOT_JS_SOURCES})
target_include_directories(aot_js PRIVATE ${HERMES_INCLUDE_DIRS})
target_compile_definitions(aot_js PRIVATE NDEBUG)
target_compile_options(aot_js PRIVATE ${MV_OPT_AOT} -w)
if(VITA)
	target_compile_options(aot_js PRIVATE -ffunction-sections -fdata-sections)
endif()

# --- stb_vorbis (compiled as C for fast Vita ARM decoding) ---
add_library(stb_vorbis STATIC src/native/vendor/stb/stb_vorbis.c)
target_include_directories(stb_vorbis PUBLIC src/native/vendor/stb)
target_compile_options(stb_vorbis PRIVATE ${MV_OPT_NATIVE} -w)

# --- Main runtime ---
add_executable(fear_and_hunger
	src/native/main.cpp
	src/native/platform/platform.cpp
	src/native/gfx/canvas2d.cpp
	src/native/gfx/pixel_pool.cpp
	src/native/gfx/image_loader.cpp
	src/native/gfx/renderer.cpp
	src/native/gfx/error_screen.cpp
	src/native/mv/tilemap_renderer.cpp
	src/native/mv/sprite_renderer.cpp
	src/native/mv/interpreter.cpp
	src/native/audio/audio.cpp
	src/native/hermes/runtime.cpp
	src/native/hermes/bindings_fs.cpp
	src/native/hermes/bindings_json.cpp
	src/native/hermes/bindings_canvas.cpp
	src/native/hermes/bindings_render.cpp
	src/native/hermes/bindings_audio.cpp
)
target_compile_definitions(fear_and_hunger PRIVATE NDEBUG)
# Only -Wformat, not -Wall: it is what makes the format(printf) attribute on
# platform::log_info/log_error check the diagnostic call sites.
target_compile_options(fear_and_hunger PRIVATE -Wformat -Werror=format)
target_include_directories(fear_and_hunger PRIVATE
	src/native
	src/native/vendor/stb
	${HERMES_INCLUDE_DIRS}
)
target_link_libraries(fear_and_hunger PRIVATE
	aot_js
	"${HERMES_VM_LIB}"
	"${HERMES_JSI_LIB}"
	stb_vorbis
)
if(HERMES_BOOST_CONTEXT_LIB AND EXISTS "${HERMES_BOOST_CONTEXT_LIB}")
	target_link_libraries(fear_and_hunger PRIVATE "${HERMES_BOOST_CONTEXT_LIB}")
endif()

if(VITA)
	set(VITA_APP_NAME "Fear & Hunger")
	set(VITA_TITLEID  "FNHV00001")
	set(VITA_VERSION  "00.85")

	target_compile_definitions(fear_and_hunger PRIVATE PLATFORM_VITA=1 USE_LIBPNG=1)
	target_compile_options(fear_and_hunger PRIVATE ${MV_OPT_NATIVE} -ffunction-sections -fdata-sections)
	# Reserve 64 KB SCE metadata headroom between segment 0 and segment 1 (VitaSDK built-in linker symbol)
	target_link_options(fear_and_hunger PRIVATE -Wl,--gc-sections -Wl,--defsym=__sce_headroom=0x10000 -Wl,--wrap=memalign -Wl,--wrap=free -Wl,--wrap=invoke_splashscreen)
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
		-Wl,--whole-archive
		pthread
		-Wl,--no-whole-archive
	)

	vita_create_self(eboot.bin fear_and_hunger UNSAFE)
	vita_create_vpk(funger.vpk ${VITA_TITLEID} eboot.bin
		VERSION ${VITA_VERSION}
		NAME "${VITA_APP_NAME}"
		FILE src/livearea/icon0.png sce_sys/icon0.png
		FILE src/livearea/bg.png sce_sys/livearea/contents/bg.png
		FILE src/livearea/startup.png sce_sys/livearea/contents/startup.png
		FILE src/livearea/template.xml sce_sys/livearea/contents/template.xml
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
	if(APPLE)
		target_link_libraries(fear_and_hunger PRIVATE "-framework CoreFoundation")
	endif()
	if(PNG_INCLUDE_DIR AND PNG_LIBRARY)
		target_compile_definitions(fear_and_hunger PRIVATE USE_LIBPNG=1)
		target_include_directories(fear_and_hunger PRIVATE ${PNG_INCLUDE_DIR})
		target_link_libraries(fear_and_hunger PRIVATE ${SDL2_LIBRARY} ${PNG_LIBRARY} z m pthread)
	else()
		target_link_libraries(fear_and_hunger PRIVATE ${SDL2_LIBRARY} m pthread)
	endif()
endif()
