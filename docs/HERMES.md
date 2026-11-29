# Static Hermes (AOT JS → C → ARMv7) on PS Vita

This document records the PS Vita port of Meta's **Static Hermes** (`facebook/hermes`, `static_h` branch, pinned to commit `4ec7194160be9ba7588ad76c7e817d0b1cd813b8`) and the end-to-end build pipeline that compiles *Fear & Hunger*'s bootstrap shim, RPG Maker MV core scripts, and all 46 enabled plugins (**55/55 AOT units**) into native PS Vita ARMv7 machine code.

---

## 1. Why Static Hermes?

- **Full game & plugin fidelity:** Executes the original RPG Maker MV core scripts, all 46 enabled plugins, and runtime `eval()` / `new Function()` formulas (damage formulas, battle action sequences, event `code 355` scripts, `code 111` branches) with real ES2020+ JavaScript semantics.
- **No JIT / RWX memory required:** `shermes -O -emit-c` compiles JS ahead-of-time into C, which `arm-vita-eabi-gcc -O2` compiles into static ARMv7 code inside `eboot.bin` (no `kubridge` or dynamic code generation).
- **No ICU or `mmap` required:** Built with `HERMES_UNICODE_LITE=ON` and a minimal `OSCompatVita.cpp` backed by `memalign`/`free`.
- **Native `RegExp.$1..$9`:** Hermes implements legacy `RegExp.$1..$9` statics natively (used heavily by Yanfly plugins).

---

## 2. PS Vita (`__vita__` / `newlib`) Patch Set

All Vita portability patches are version-controlled in [src/hermes/vita_compat/](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/vita_compat/) (`hermes-vita.patch` + `OSCompatVita.cpp`) and applied automatically by [docker/hermes-vita.Dockerfile](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docker/hermes-vita.Dockerfile):

| Component | Change | Reason |
| --- | --- | --- |
| `lib/Support/OSCompatVita.cpp` | New file (modeled on `OSCompatEmscripten.cpp`) | Implements VM memory via `memalign`/`free` (4 KB pages), stack bounds via `sceKernelGetThreadInfo`, thread ID via `sceKernelGetThreadId`, and CPU time via `sceKernelGetProcessTimeWide`. |
| `lib/Support/OSCompatPosix.cpp`, `StackExecutor.cpp` | Added `&& !defined(__vita__)` guards | Disables POSIX `mmap`/`sigaltstack` and Boost.Context fibers on Vita. |
| `cmake/modules/Hermes.cmake` & `API/jsi/CMakeLists.txt` | Added `OR VITA`, disabled link version scripts and `POSITION_INDEPENDENT_CODE` | `vita-elf-create` forbids PIC/GOT relocations (`R_ARM_BASE_PREL`) in static libraries (`libhermesvm_a.a`, `libjsi.a`). |
| `include/hermes/VM/sh_runtime.h` | Increased `SHRuntime::units[8]` → `units[128]` | Accommodates all 55 AOT units (bootstrap + 8 core scripts + 46 plugins). |
| `include/hermes/VM/sh_legacy_value.h` | Changed `_sh_ljs_get_tag` / `_sh_ljs_get_etag` return type to `intptr_t` | Prevents ARM EABI `-fshort-enums` from narrowing `enum HVTag` (`-9..-1`) to `int8_t` (which caused `ldrsb.w` to misidentify normal doubles with byte 6 `== 0xFF` as JS objects). `CMakeLists.txt` also passes `-fno-short-enums` on `aot_js`. |
| `include/hermes/VM/static_h.h` | Guarded `_setjmp`/`_longjmp` with `&& !defined(__vita__)` | Vita `newlib` provides standard `setjmp`/`longjmp`. |
| `SamplingProfilerDefs.h`, `ProcessStats.cpp` | Added `\|\| defined(__vita__)` alongside `__EMSCRIPTEN__` | Disables `SIGPROF` profiler and `/proc/self/statm`. |
| `Runtime.cpp`, `StaticHInit.cpp`, `Math.cpp`, `DateCache.cpp` | `__builtin_alloca`, `malloc+memcpy` instead of `strdup`, `M_*` math fallbacks, `makeDate` offset | Strict `-std=c++17` + Vita `newlib` compatibility. |
| `InternalJavaScript/CMakeLists.txt` & `extensions/CMakeLists.txt` | Added `HERMES_PREBUILT_INTERNAL_JS_DIR` & `HERMES_PREBUILT_EXTENSIONS_HBC` | Reuses host-generated internal JS/HBC during Vita cross-compilation without QEMU. |
| `external/llvh/lib/Support/` | `#ifdef __vita__` guards/stubs | Stubs unsupported POSIX APIs (`strerror_r`, `mmap`, `sigaction`, `pread`, `symlink`, `realpath`, `futimens`, `uname`, `getrusage`, `arc4random`). |

### Critical Vita Linker & Runtime Notes
1. **Weak `pthread` symbols:** VitaSDK links `pthread` lazily, leaving `pthread_once` unresolved for `std::call_once` (`hermes::vm::buildMetadataTable`). [CMakeLists.txt](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/CMakeLists.txt) links `-Wl,--whole-archive pthread -Wl,--no-whole-archive`.
2. **Isolated 48 MB `HermesHeap` Pool (`--wrap=memalign` / `--wrap=free`):** Hermes's HadesGC allocates 4 MB-aligned segments via `memalign(4 MB, 4 MB)`. On PS Vita, allocating those out of `newlib`'s `dlmalloc` heap causes fragmentation failures when `Canvas2D` allocations interleave. [CMakeLists.txt](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/CMakeLists.txt) passes `-Wl,--wrap=memalign -Wl,--wrap=free`, and [src/main.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/main.cpp) reserves a dedicated **48 MB** `sceKernelAllocMemBlock` pool at startup (before `vitaGL`/SDL2) so 4 MB HadesGC segments never collide with `newlib` heap fragmentation.
3. **Release ABI match:** Because `libhermesvm_a.a` is built with `-DNDEBUG`, both `aot_js` and `fear_and_hunger` define `NDEBUG` so generated C units reference `_sh_model_s22_p4`.
4. **No re-entrant `evaluateSHUnit()`:** Calling `evaluateSHUnit()` inside a JSI `HostFunction` (`__native.evalScript`) corrupts the active interpreter frame. [JsRuntime::eval_script_from_js()](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/runtime.cpp) queues nested script loads when `eval_depth_ > 0` and flushes them at top-level.
5. **Shutdown GC finalizer safety:** [JsRuntime::shutdown()](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/runtime.cpp) sets `shutting_down_ = true` before destroying `rt_` so `~CanvasHandleState` finalizers don't touch the renderer during teardown.

---

## 3. Lexical `eval()` Patching (`tools/js_patch.py`)

Static Hermes treats all `eval()` calls as **indirect** (global-scope) by design, even in bytecode mode. [tools/js_patch.py](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/tools/js_patch.py) rewrites lexical `eval()` sites into explicit `new Function(...).call(this, ...)` calls before `shermes` compiles them, covering:

- **`js/rpg_objects.js`:** Damage formulas (`a, b, v, s`), `Game_Interpreter` script calls (`code 355`), conditional script branches (`code 111`), and variable scripts (`code 122`).
- **12 Yanfly / Olivia / HIME plugins:**
  - `YEP_BattleEngineCore` (action sequence conditions, `setActorHome` X/Y, `Game_Action.speed`, `Window_BattleEnemy.autoSelect`)
  - `YEP_BaseParamControl` (param formula/min/max, `Game_Action.lukEffectRate`)
  - `YEP_DamageCore`, `YEP_BuffsStatesCore`, `YEP_X_CriticalControl`
  - `YEP_OptionsCore`, `YEP_MainMenuManager` (including 700 boot-time `eval(Yanfly.line)` calls and runtime `eval()` sites), `YEP_StatusMenuCore`, `YEP_ItemSynthesis`
  - `Olivia_OctoBattle`, `HIME_DisabledChoiceConditions`, `HIME_ConditionalChoiceText`

[tools/js_compile.py](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/tools/js_compile.py) bundles `src/shim/01_env.js`..`06_runtime_loop.js`, applies `js_patch.py`, runs `shermes -O -emit-c` across all 55 units, and writes C files incrementally (preserving mtimes of unchanged units for fast rebuilds).

---

## 4. Reproducible Build Instructions

### PS Vita (Docker Compose — Recommended)
The Docker image [docker/hermes-vita.Dockerfile](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docker/hermes-vita.Dockerfile) builds both host `shermes` and Vita `libhermesvm_a.a`/`libjsi.a` into `/opt/hermes-vita` once, then reuses them for fast incremental VPK builds:

```bash
# 1. Decrypt assets, split heavy JSONs, pre-decode PNGs to 16-bit/half-res FHT2 .fhtex, and pack build/game.pak (469 MB)
docker compose run --rm bundle

# 2. AOT-compile 55 JS units + cross-compile C++ runtime -> build/vita_sh/FearAndHunger.vpk (6.6 MB)
docker compose run --rm vita
```

### macOS Desktop Build (for local testing)
```bash
./tools/setup_hermes_macos.sh   # One-time: clones & builds shermes + libhermesvm_a.a
./tools/build_macos.sh          # Builds build/macos_sh/fear_and_hunger
```

---

## 5. Hardware Verification Status (PS Vita)
Verified on real PS Vita hardware:
- **Boot & Transitions:** Boots to Pretitle in **~5.9 s** and Title in **~10.7 s** (down from ~25.1 s); `Scene_Load` / `Scene_Menu` open in **~89–91 ms** (down from ~820–875 ms); `Scene_Battle` enters in **~340 ms** (down from ~4.0 s). Full Pretitle → Title → Character Select → Name Entry → Gameplay flow verified.
- **Performance:** **60 FPS** on Title, Menus, and light maps (`Map 10`); **46–61 FPS** in `Scene_Battle`; **24.5–30.2 FPS** in dense dungeons (`Map 006`, including active guard chases with A* spatial hash); **35–42 FPS** in main dungeon halls (`Map 76`) — all with batched GPU `TilemapRenderer`, **Native GPU `TerraxLighting`** (`render` ~4–8 ms/frame), and `1.0×` real-time movement scaling.
- **Stability & Memory:** Zero crashes/OOM across dense maps (`Map 75` with 344 events, `Map 77`, `Map 006`) and full battles; JS heap stays at **~10–30 MB** inside the isolated 48 MB `HermesHeap` pool.
