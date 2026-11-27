# Static Hermes (AOT JS → C → ARMv7) on PS Vita

This document records the PS Vita port of Meta's **Static Hermes** (`facebook/hermes`, `static_h` branch) and the end-to-end pipeline for ahead-of-time compiling *Fear & Hunger*'s original RPG Maker MV JavaScript (`pixi.js`, `rpg_*.js`, and all 46 enabled plugins) into native PS Vita ARMv7 machine code.

---

## 1. Why Static Hermes?

- **Full game & plugin fidelity:** Executes the original RPG Maker MV core scripts, all 46 enabled plugins, and runtime `eval()` (damage formulas, event `code 355` scripts, `code 111` script branches) with real JavaScript semantics.
- **No JIT / RWX memory required:** `shermes` compiles JS ahead-of-time into C (`-emit-c`), which `arm-vita-eabi-gcc -O2` compiles into standard static ARMv7 code inside `eboot.bin` (no `kubridge` or dynamic code generation needed).
- **No ICU or `mmap` required:** Built with `HERMES_UNICODE_LITE=ON` and a minimal `OSCompatVita.cpp` backed by `memalign`/`free`.

---

## 2. PS Vita (`__vita__` / `newlib`) Patches in `third_party/hermes/`

All Vita portability changes are isolated inside `third_party/hermes/`:

| File | Change | Reason |
| --- | --- | --- |
| `lib/Support/OSCompatVita.cpp` | New file (modeled on `OSCompatEmscripten.cpp`) | Implements VM memory via `memalign`/`free` (4 KB pages), stack bounds via `sceKernelGetThreadInfo`, thread ID via `sceKernelGetThreadId`, and CPU time via `sceKernelGetProcessTimeWide`. |
| `lib/Support/OSCompatPosix.cpp` | Added `&& !defined(__vita__)` guard | Prevents compiling Linux/macOS `mmap`/`sigaltstack` code on Vita. |
| `lib/Support/CMakeLists.txt` | Added `OSCompatVita.cpp` | Includes the Vita OSCompat implementation in `hermesSupport`. |
| `lib/Support/StackExecutor.cpp` | Added `&& !defined(__vita__)` guard | Disables Boost.Context fibers and uses the built-in fallback. |
| `cmake/modules/Hermes.cmake` | Added `OR VITA` to platform check; disabled link version script on `VITA` | Recognizes VitaSDK's `VITA` target as Unix-like without GNU version scripts. |
| `include/hermes/VM/static_h.h` | Guarded `_setjmp`/`_longjmp` with `&& !defined(__vita__)` | Vita `newlib` provides standard `setjmp`/`longjmp`, not BSD `_setjmp`/`_longjmp`. |
| `include/hermes/VM/Profiler/SamplingProfilerDefs.h` | Added `\|\| defined(__vita__)` alongside `__EMSCRIPTEN__` | Disables POSIX `SIGPROF` sampling profiler (unavailable on Vita). |
| `lib/VM/Instrumentation/ProcessStats.cpp` | Added `\|\| defined(__vita__)` alongside `__EMSCRIPTEN__` | Returns `0` for RSS/VA stats (no `/proc/self/statm`). |
| `lib/VM/Runtime.cpp` | `alloca(amount)` → `__builtin_alloca(amount)` | `alloca` is not exposed under strict `-std=c++17` in Vita `newlib`. |
| `lib/VM/StaticHInit.cpp` | Replaced `::strdup` with `malloc` + `memcpy` | `strdup` is not declared under strict `-std=c++17` in Vita `newlib`. |
| `lib/VM/JSLib/Math.cpp` | Added `#ifndef M_E` .. `M_SQRT2` fallback constants | Strict `-std=c++17` hides BSD `M_*` math macros in `newlib`. |
| `lib/VM/JSLib/DateCache.cpp` | Guarded `::tzset()` and used `makeDate` offset math (same as Windows) | Vita `newlib` `struct tm` has no `tm_gmtoff` and no `::tzset`. |
| `lib/InternalJavaScript/CMakeLists.txt` & `API/hermes/extensions/CMakeLists.txt` | Added `HERMES_PREBUILT_INTERNAL_JS_DIR` and `HERMES_PREBUILT_EXTENSIONS_HBC` options | Allows Vita cross-builds to reuse host-generated `internal_unit.c`, `InternalBytecode.hbc`, and `ExtensionsBytecode.hbc` without running target binaries under QEMU. |
| `external/llvh/lib/Support/` (`Errno.cpp`, `MemoryBuffer.cpp`, `Signals.cpp`, `Unix/{Host,Memory,Path,Process,Program}.inc`) | Added `#ifdef __vita__` guards/stubs | Stubs unsupported POSIX APIs (`strerror_r`, `mmap`, `sigaction`, `pread`, `symlink`, `realpath`, `futimens`, `uname`, `getrusage`, `arc4random`). |

---

## 3. Reproducible Build Instructions

### Step 1: Clone Static Hermes
```bash
git clone --depth 1 --branch static_h https://github.com/facebook/hermes.git third_party/hermes
```

### Step 2: Build Host Compilers (`shermes`, `hermesc`) & Prebuilt Internal JS on macOS
```bash
cmake -S third_party/hermes -B build/hermes_macos \
  -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_MAKE_PROGRAM=/Library/Developer/CommandLineTools/usr/bin/make \
  -DCMAKE_C_COMPILER=/Library/Developer/CommandLineTools/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/Library/Developer/CommandLineTools/usr/bin/clang++ \
  -DCMAKE_OSX_SYSROOT=/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk \
  -DHERMES_ENABLE_DEBUGGER=OFF \
  -DHERMES_ENABLE_INTL=OFF \
  -DHERMES_BUILD_APPLE_FRAMEWORK=OFF \
  -DHERMES_ENABLE_TEST_SUITE=OFF

cmake --build build/hermes_macos \
  --target shermes hermesc hermesInternalUnit_obj hermesInternalBytecode_obj ExtensionsBytecodeInclude -j8
```

Produces:
- `build/hermes_macos/bin/shermes` (AOT JS → C compiler)
- `build/hermes_macos/lib/InternalJavaScript/{internal_unit.c,InternalBytecode.hbc}`
- `build/hermes_macos/API/hermes/extensions/ExtensionsBytecode.hbc`

### Step 3: Cross-Compile `libhermesvm_a.a` & `libjsi.a` for PS Vita (Docker)
```bash
docker run --rm -v "$(pwd):/work" -w /work vitasdk/vitasdk:latest bash -c '
set -e
cmake -S third_party/hermes -B build/hermes_vita \
  -DCMAKE_TOOLCHAIN_FILE="$VITASDK/share/vita.toolchain.cmake" \
  -DCMAKE_BUILD_TYPE=Release \
  -DHERMES_ENABLE_DEBUGGER=OFF \
  -DHERMES_ENABLE_INTL=OFF \
  -DHERMES_UNICODE_LITE=ON \
  -DHERMES_ENABLE_TEST_SUITE=OFF \
  -DHERMES_BUILD_APPLE_FRAMEWORK=OFF \
  -DHERMES_USE_BOOST_CONTEXT=OFF \
  -DHERMES_ENABLE_TOOLS=ON \
  -DHERMES_PREBUILT_INTERNAL_JS_DIR=/work/build/hermes_macos/lib/InternalJavaScript \
  -DHERMES_PREBUILT_EXTENSIONS_HBC=/work/build/hermes_macos/API/hermes/extensions/ExtensionsBytecode.hbc \
  -DCMAKE_CXX_FLAGS="-O2 -ffunction-sections -fdata-sections" \
  -DCMAKE_C_FLAGS="-O2 -ffunction-sections -fdata-sections"
cmake --build build/hermes_vita --target hermesvm_a -j8
'
```

Produces:
- `build/hermes_vita/lib/libhermesvm_a.a` (`~12 MB`)
- `build/hermes_vita/jsi/libjsi.a`

### Step 4: Compile Game JS to C with `shermes`
```bash
./build/hermes_macos/bin/shermes -O -emit-c \
  -exported-unit=rpg_core \
  -o build/aot_js/rpg_core.c \
  data/game/www/js/rpg_core.js
```

Verified AOT compilation results on *Fear & Hunger*:
- `pixi.js`: **OK**
- `rpg_core.js`, `rpg_managers.js`, `rpg_objects.js`, `rpg_sprites.js`, `rpg_windows.js`, `rpg_scenes.js`: **6/6 OK**
- Enabled plugins (`js/plugins/*.js`, excluding disabled Steamworks/desktop plugins): **46/46 OK**

### Step 5: Compile & Link into a PS Vita `eboot.bin`
> **Important ABI note:** Because `libhermesvm_a.a` is built in `Release` mode (`-DNDEBUG`), all generated `.c` units **must** also be compiled with `-DNDEBUG` so they reference `_sh_model_s22_p4` instead of `_sh_model_s22_p4_dbg`.

```bash
arm-vita-eabi-gcc -O2 -DNDEBUG -ffunction-sections -fdata-sections -w \
  -Ithird_party/hermes/include -Ibuild/hermes_vita/lib/config \
  -c rpg_core.c -o rpg_core.o

arm-vita-eabi-g++ -Wl,--gc-sections main.o rpg_core.o \
  build/hermes_vita/lib/libhermesvm_a.a \
  build/hermes_vita/jsi/libjsi.a \
  -lSceLibKernel_stub -lpthread -lm -o test.elf

vita-elf-create test.elf test.velf
vita-make-fself -s test.velf eboot.bin
```

Verified output: `rpg_core.o` (`852 KB`), `eboot.bin` (`5.4 MB`), zero undefined symbols.

---

## 4. Known Notes & Next Integration Steps

1. **5 direct `eval()` sites in `rpg_objects.js`:**
   `shermes` warns on 5 lexical `eval()` calls in `rpg_objects.js` (lines `1697`, `7093`, `9307`, `9444`, `10500` — damage formulas and `Game_Interpreter` script calls). Before running `shermes`, transform these to `new Function(...)` (passing `(a, b, v, s)` for `evalDamageFormula` and `.call(this)` for `Game_Interpreter`) so they execute with full lexical/receiver access.
2. **Runtime integration (`src/`):**
   - Add `tools/js_compile.py` to transform and compile `pixi.js`, `rpg_*.js`, and all 46 enabled plugins into `build/aot_js/*.c`.
   - Port `src/js_engine.cpp` from QuickJS (`JSContext`) to Hermes (`SHRuntime` + `facebook::jsi::Runtime`), reusing the existing SDL2/vitaGL Canvas2D, `FHPAK001` VFS, Vita controller, and OGG audio bindings.
   - Register all compiled `SHUnit`s at startup with `_sh_initialize_units(...)` and benchmark real FPS on PS Vita (`Map074` & `Map001`).
