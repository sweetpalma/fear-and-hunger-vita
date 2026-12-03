# Static Hermes (Fear & Hunger Vita)

## 1. Why Static Hermes?

- **Full game & plugin fidelity:** Executes the original RPG Maker MV core scripts, all 46 enabled plugins, and runtime  `eval` formulas with real JavaScript semantics.
- **No JIT required:** Static Hermes compiles JS into C, which GCC then compiles into static ARMv7 code - requiring no `kubridge` or dynamic code generation.
- **Native Regular Expressions:** Hermes implements legacy `RegExp.$1..$9` statics natively - which is used heavily by Yanfly plugins.

## 2. Vita Patches

All portability patches are version-controlled in [src/native/hermes/vita_compat/](../src/native/hermes/vita_compat/) and applied automatically during [Docker Build](../docker/hermes-vita.Dockerfile):

- **`lib/Support/OSCompatVita.cpp`:**
  - **Change:** New file (modeled on `OSCompatEmscripten.cpp`)
  - **Reason:** Implements VM memory via `memalign`/`free` (4 KB pages), stack bounds via `sceKernelGetThreadInfo`, thread ID via `sceKernelGetThreadId`, and CPU time via `sceKernelGetProcessTimeWide`.
- **`lib/Support/OSCompatPosix.cpp`, `StackExecutor.cpp`:**
  - **Change:** Added `&& !defined(__vita__)` guards
  - **Reason:** Disables POSIX `mmap`/`sigaltstack` and fibers on Vita.
- **`cmake/modules/Hermes.cmake` & `API/jsi/CMakeLists.txt`:**
  - **Change:** Added `OR VITA`, disabled link version scripts and `POSITION_INDEPENDENT_CODE`
  - **Reason:** `vita-elf-create` forbids PIC/GOT relocations (`R_ARM_BASE_PREL`) in static libraries (`libhermesvm_a.a`, `libjsi.a`).
- **`include/hermes/VM/sh_runtime.h`:**
  - **Change:** Increased `SHRuntime::units[8]` → `units[128]`
  - **Reason:** Accommodates all 55 AOT units (bootstrap + 8 core scripts + 46 plugins).
- **`include/hermes/VM/sh_legacy_value.h`:**
  - **Change:** Changed `_sh_ljs_get_tag` / `_sh_ljs_get_etag` return type to `intptr_t`
  - **Reason:** Prevents ARM EABI `-fshort-enums` from narrowing `enum HVTag` (`-9..-1`) to `int8_t` (which caused `ldrsb.w` to misidentify normal doubles with byte 6 `== 0xFF` as JS objects).
- **`include/hermes/VM/static_h.h`:**
  - **Change:** `_sh_ljs_strict_equal_inline` stores the tag in `intptr_t tag` instead of `enum HVTag tag`.
  - **Reason:** With the getters returning `intptr_t`, the enum declaration fails in C++ ("invalid conversion from `intptr_t` to `HVTag`"). It is the only such caller.
- **`include/hermes/VM/static_h.h` (setjmp):**
  - **Change:** Guarded `_setjmp`/`_longjmp` with `&& !defined(__vita__)`
  - **Reason:** Vita `newlib` provides standard `setjmp`/`longjmp`.
- **`SamplingProfilerDefs.h`, `ProcessStats.cpp`:**
  - **Change:** Added `\|\| defined(__vita__)` alongside `__EMSCRIPTEN__`
  - **Reason:** Disables `SIGPROF` profiler and `/proc/self/statm`.
- **`Runtime.cpp`, `StaticHInit.cpp`, `Math.cpp`, `DateCache.cpp`:**
  - **Change:** `__builtin_alloca`, `malloc+memcpy` instead of `strdup`, `M_*` math fallbacks, `makeDate` offset
  - **Reason:** Strict `-std=c++17` + Vita `newlib` compatibility.
- **`InternalJavaScript/CMakeLists.txt` & `extensions/CMakeLists.txt`:**
  - **Change:** Added `HERMES_PREBUILT_INTERNAL_JS_DIR` & `HERMES_PREBUILT_EXTENSIONS_HBC`
  - **Reason:** Reuses host-generated internal JS/HBC during Vita cross-compilation without QEMU.
- **`external/llvh/lib/Support/`:**
  - **Change:** `#ifdef __vita__` guards/stubs
  - **Reason:** Stubs unsupported POSIX APIs (`strerror_r`, `mmap`, `sigaction`, `pread`, `symlink`, `realpath`, `futimens`, `uname`, `getrusage`, `arc4random`).

## 3. Critical Vita Linker & Runtime Notes
 - **Weak `pthread` symbols:** VitaSDK links `pthread` lazily, leaving `pthread_once` unresolved for `std::call_once` (`hermes::vm::buildMetadataTable`). [CMakeLists.txt](../CMakeLists.txt) links `-Wl,--whole-archive pthread -Wl,--no-whole-archive`.
 - **Isolated 64 MB `HermesHeap` Pool:** Hermes's HadesGC allocates 4 MB-aligned segments via `memalign(4 MB, 4 MB)`. On PS Vita, allocating those out of `newlib`'s `dlmalloc` heap causes fragmentation failures when `Canvas2D` allocations interleave. [CMakeLists.txt](../CMakeLists.txt) passes `-Wl,--wrap=memalign -Wl,--wrap=free`, and [src/native/main.cpp](../src/native/main.cpp) reserves a dedicated **64 MB** (`68 MB` with 4 MB alignment slack, `mv_config::kHermesHeapBytes`) `sceKernelAllocMemBlock` pool at startup (before `vitaGL`/SDL2) so 4 MB HadesGC segments never collide with `newlib` heap fragmentation.
 - **Release ABI match:** Because `libhermesvm_a.a` is built with `-DNDEBUG`, both `aot_js` and `fear_and_hunger` define `NDEBUG` so generated C units reference `_sh_model_s22_p4`.
 - **No re-entrant `evaluateSHUnit()`:** Calling `evaluateSHUnit()` inside a JSI `HostFunction` (`__native.evalScript`) corrupts the active interpreter frame. [JsRuntime::eval_script_from_js()](../src/native/hermes/runtime.cpp) queues nested script loads when `eval_depth_ > 0` and flushes them at top-level.
 - **Shutdown GC finalizer safety:** [JsRuntime::shutdown()](../src/native/hermes/runtime.cpp) sets `shutting_down_ = true` before destroying `rt_` so `~CanvasHandleState` finalizers don't touch the renderer during teardown.

## 4. Build & VM Tuning

Verified against the VitaSDK toolchain in [docker/hermes-vita.Dockerfile](../docker/hermes-vita.Dockerfile) rather than assumed:

- **CPU flags need nothing added.** `arm-vita-eabi-gcc` 15.2 is configured `--with-arch=armv7-a --with-tune=cortex-a9 --with-fpu=neon --with-float=hard`, and reports defaults of `-march=armv7-a+simd -mtune=cortex-a9 -mfpu=neon -mfloat-abi=hard`. Passing `-mcpu=cortex-a9` or `-mfpu=neon` explicitly changes nothing.
- **`-mthumb` is the default**, which is the one CPU choice actually open. Thumb-2 is ~30% denser (the Cortex-A9 has a 32 KB I-cache) and usually within a few percent of ARM mode, so it stays the default; `cmake -DMV_ARM_MODE=ON` switches to `-marm` for an on-device A/B.
- **`-O2` was silently downgrading the toolchain's Release default.** `vita.toolchain.cmake` sets `CMAKE_C[XX]_FLAGS_RELEASE` to `-O3 -DNDEBUG`, and `target_compile_options()` appends after it, so the last `-O` wins. The native runtime and `stb_vorbis` were therefore built at `-O2` while `libhermesvm_a.a` was at `-O3`. The level is now an explicit knob: `MV_OPT_NATIVE` (`-O3`, for the renderer/Canvas2D/tilemap/mixer loops) and `MV_OPT_AOT` (`-O2`, since the 55 generated units are mostly VM calls where `-O3` mainly inflates code size).
- **HadesGC init size == max size (64 MB).** [src/native/main.cpp](../src/native/main.cpp) already reserves the full 64 MB (`mv_config::kHermesHeapBytes`) as a dedicated `sceKernelAllocMemBlock` pool before vitaGL/SDL2 start, so a smaller initial size saved no memory -- it only made the GC collect against a lower threshold and grow in 4 MB steps during play.

### Static Builtins

`shermes` supports `-fstatic-builtins`, which turns recognised builtin calls into direct `CallBuiltin` dispatch and freezes those builtins at runtime. It is **not** enabled, for two measured reasons:

- The builtin list (`hermes/FrontEndDefs/Builtins.def`, 29 entries) covers `Math.*`, `Object.*`, `JSON.parse`/`stringify`, `Array.from`/`isArray` and `String.fromCharCode` -- but **no** `Array.prototype.*` or `String.prototype.*` methods, and not `Math.random`. The hot MV paths lean on array and string instance methods, so the upside is modest.
- The list includes `NORMAL_METHOD(globalThis, eval)`, and [src/shim/core/env.js](../src/shim/core/env.js) deliberately replaces `global.eval` with a fast path for literal plugin parameters (`'true'`/`'false'`/numbers), avoiding ~3.8 ms of Hermes parsing per call across 139+ Yanfly param evals at boot. Freezing `eval` would either reject that override or bypass it.

A scan of the 8 core scripts and 46 enabled plugins found **zero** overwrites of real builtins (only 7 additions of new names such as `Array.prototype.clone` and `Math.randomInt`, which are safe). So the only blocker is our own `eval` override. If static builtins is ever wanted, the route is to convert that fast path from a global override into patched call sites in [tools/js_patch.py](../tools/js_patch.py), the same technique already used for lexical `eval`.

## 5. Lexical Eval Patching

Static Hermes treats all `eval()` calls as global scope by design, even in bytecode mode. [Patching script](../tools/js_patch.py) rewrites lexical eval sites into explicit Function calls before Static Hermes compiles them.

[Compilation script](../tools/js_compile.py) then bundles Javascript files, patches, runs Static Hermes across all 55 units, and writes C files incrementally.

An `eval()` site that is *not* rewritten still compiles, but Static Hermes evaluates it in global scope, so it only fails at runtime — possibly hours into a playthrough — when the formula references a local variable. Two rules in [tools/js_patch.py](../tools/js_patch.py) guard against that:

- **Every listed pattern must match.** An unmatched pattern raises `PatchError` and fails the build, naming the file and the pattern. Previously a stale pattern was skipped silently.
- **Longest pattern first.** Some patterns are supersets of others, so the most specific one is applied before a general one can clobber its site. `Game_Action.prototype.customEffectEval` (which binds `value`, `attacker`, `defender`, `a`, `b` and returns `value`) and `Game_Battler.prototype.customEffectEval` (a void call) share the same 3-line prefix in `YEP_BuffsStatesCore`; matching by list order gave the value-returning site the void replacement, silently discarding every custom state value modifier.
