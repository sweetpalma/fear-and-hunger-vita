# Global Architecture (Fear & Hunger Vita)

## 1. Overall Considerations

**Fear & Hunger** is built using **RPG Maker MV**, which requires dynamic JavaScript environment to run, making PS Vita port non-trivial overall. 

Potential approaches were:

- **Chromium on Vita:**
  - **Pros:** Full browser API
  - **Cons:** Impossible - PS Vita has a quad-core ARM Cortex-A9 @ 444 MHz and ~256 MB usable RAM.
- **Full Native Rewrite:**
  - **Pros:** Lowest RAM & max FPS
  - **Cons:** Reimplementing 46+ plugins, and hundreds of `eval()` formulas is massive and error-prone.
- **QuickJS:**
  - **Pros:** Easy to embed.
  - **Cons:** No AoT - result is too slow on Vita's 444 MHz ARM CPU for dense RPG Maker MV maps.
- **Static Hermes (Chosen):**
  - **Pros:** Compiles JavaScript code into native ARMv7 C code with no JIT required, allowing to skip Pixi.JS & WebGL overhead by rendering natively on GPU in C++.
  - **Cons:** Requires explicit lexical `eval()` patches and a DOM/Canvas/Audio compatibility layer.

## 2. High-Level System Architecture

```mermaid
flowchart TD
    subgraph Game["Fear & Hunger JavaScript Code"]
        Shim["Modular Shim (src/shim)"]
        RPG["RPGMV + 46 Plugins"]
        Data["Game Data + Maps"]
    end

    subgraph Native["C++17 Native Runtime (src/)"]
        Hermes["Static Hermes VM <br/>(src/native/hermes/)"]
        Loader["Async ImageLoader<br/>(src/native/gfx/image_loader.cpp)"]
        C2D["GPU Canvas2D<br/>(src/native/vendor/)"]
        Tile["GPU Tile Maps<br/>(src/native/mv/tilemap_renderer.cpp)"]
        Spr["GPU Sprite Batcher<br/>(src/native/mv/sprite_renderer.cpp)"]
        Interp["Native GameInterpreter<br/>(src/native/mv/interpreter.cpp)"]
        Ren["Hardware 2D Renderer (src/native/gfx/renderer.cpp)"]
        Aud["Audio Mixer (src/native/audio/audio.cpp)"]
        VFS["Platform Code (src/native/platform/platform.cpp)"]
    end

    subgraph OS["Target Platforms"]
        Mac["macOS (SDL2 Metal + Headless Mode)"]
        Vita["PS Vita (SDL2 vitaGL)"]
    end

    RPG --> Shim
    Data --> Shim
    Shim --> Hermes
    Hermes --> Loader
    Hermes --> C2D
    Hermes --> Tile
    Hermes --> Spr
    Hermes --> Interp
    Hermes --> Ren
    Hermes --> Aud
    Hermes --> VFS
    Loader --> C2D
    Loader --> VFS
    C2D --> Ren
    Tile --> Ren
    Spr --> Ren
    Ren --> Mac
    Ren --> Vita
    Aud --> Mac
    Aud --> Vita
    VFS --> Mac
    VFS --> Vita
```

---

## 3. Component Breakdown

- **[src/native/vita_config.h](../src/native/vita_config.h):**
  - **Responsibility:** Single source of truth (`namespace mv_config`) for all runtime memory, cache, and threading budgets across Vita and desktop builds (heaps, Hermes GC pool, VRAM cache, Canvas2D CPU cap, ImageLoader threads/stack, and Audio mixer limits).
- **[src/native/main.cpp](../src/native/main.cpp):**
  - **Responsibility:** Entry point, Vita stack/heap and isolated Hermes pool declarations (sized from [src/native/vita_config.h](../src/native/vita_config.h)), SDL2 window & input loop, deadline-based frame pacing (`MV.flags.frameCap` via `__native.setFrameCap`), and 60-frame `Heartbeat:` telemetry.
- **[src/native/platform/platform.cpp](../src/native/platform/platform.cpp):**
  - **Responsibility:** Cross-platform paths, Vita clock boost (`444 MHz`), debug logger, buffered streaming file writer (`open_write_stream` / `write_stream_chunk` / `close_write_stream`), `locate_file()` (`FileSlice` resolver for streaming directly from `game.pak` or loose files), and PAK single-file virtual archive loader (single-read TOC and zero-copy `read_file_text()` on Vita).
- **[src/native/hermes/runtime.cpp](../src/native/hermes/runtime.cpp):**
  - **Responsibility:** Static Hermes VM lifecycle (init/max Vita GC heap sized to `mv_config::kHermesHeapBytes`), AoT unit lookup and execution (`mv_find_aot_unit`), deferred script queue, frame tick, and async image completion flush with automatic CPU pixel eviction above `mv_config::kVitaMaxCanvasCpuBytes`.
- **[src/native/hermes/bindings_*.cpp](../src/native/hermes/bindings_internal.h):**
  - **Responsibility:** Modular JSI host bindings split across `bindings_fs.cpp`, `bindings_canvas.cpp`, `bindings_render.cpp`, and `bindings_audio.cpp`.
- **[src/native/gfx/image_loader.cpp](../src/native/gfx/image_loader.cpp):**
  - **Responsibility:** Multi-threaded `pthread` worker pool (`mv_config::kImageLoaderThreads` threads, `mv_config::kImageLoaderStackBytes` stack each) that reads and decodes `.mvtex`/`.png` images on Vita's idle CPU cores without blocking the main thread.
- **[src/native/gfx/canvas2d.cpp](../src/native/gfx/canvas2d.cpp):**
  - **Responsibility:** Lazy-allocated Canvas2D (0 bytes for empty/cleared mutable canvases), on-demand reloadable file-backed surfaces, zero-dependency **LZ4 `MVT2` (16-bit/half-res) & `MVTX` (32-bit)** decoder (`~30×` faster than `libpng`).
- **[src/native/mv/tilemap_renderer.cpp](../src/native/mv/tilemap_renderer.cpp):**
  - **Responsibility:** Batched GPU tilemap renderer drawing visible `18×14` lower/upper layers pass-by-pass, with animated autotiles (`A1`–`A4`) straight from GPU textures.
- **[src/native/mv/sprite_renderer.cpp](../src/native/mv/sprite_renderer.cpp):**
  - **Responsibility:** Batched GPU sprite renderer (`__native.renderSpriteBatch`) that consumes a packed `Float32Array` from `src/shim/core/pixi.js` in a single JSI call and merges consecutive same-texture / same-blendMode axis-aligned sprites into one `SDL_RenderGeometry` draw call while preserving exact z-order.
- **[src/native/mv/interpreter.cpp](../src/native/mv/interpreter.cpp):**
  - **Responsibility:** Complete native RPG Maker MV `Game_Interpreter` covering all 112 event commands (`101`–`603` plus continuation/no-op codes `0`, `401`, `404`, `405`, `408`, `412`, `505`, `604`, `605`, `655`) and its `__native.interp*` JSI bindings.
  - **Bytecode Compiler:** Command lists with `>= 16` commands are compiled on their 2nd run (`__native.interpCompile`) into a flat C++ `CompiledList` (capped at 1,024 lists) with precomputed O(1) `skipBranch`, `413` Repeat Above, `113` Break Loop, and `119` Jump to Label targets plus unpacked integer parameters.
  - **Zero-JSI Fast Paths:** Maintains C++ mirrors for switches, variables, self-switches, actors (`in_party`, `class_id`, `name`, `skills` including `addedSkills()`, `weapons`, `armors`, `states`), and an inline per-run branch cache (`indents 0..31`), plus a pre-interned `jsi::PropNameID` cache (`PropCache`, released in `shutdown_jsi()` before `HermesRuntime` teardown). Control-flow and state loops run purely in C++ with native `platform::now_ms()` deadline checks every 32 commands.
  - **No-Op Refresh Skip & Plugin Compatibility:** `command322` (Change Actor Images) skips setters and `$gamePlayer.refresh()` when all 5 image fields are already unchanged. Plugin-overridden commands (`101` `YEP_MessageCore`, `126`–`128` `TinyGetInfoWnd`, `201` `OrangeAutoSave`, `203` `YEP_SaveEventLocations`) and hooked helpers (`setupChoices`, `character`, `gameDataOperand`, `updateWaitMode`, `pluginCommand`) automatically delegate back to JS, and `_index`/`_indent`/`_waitCount`/`_branch` stay synchronized for `JsonEx` saves.
- **[src/native/gfx/renderer.cpp](../src/native/gfx/renderer.cpp):**
  - **Responsibility:** Hardware-accelerated SDL OpenGLES renderer. Immediately drops CPU pixel buffers of file-backed images after GPU upload, enforces an LRU VRAM cache (`mv_config::kMaxVramBytes`) with OOM eviction retry, and provides a native GPU **TerraxLighting lightmap**.
- **[src/native/audio/audio.cpp](../src/native/audio/audio.cpp):**
  - **Responsibility:** Thread-safe 44.1 kHz stereo SDL audio mixer with per-sound loop, volume, pitch (linear-interpolated resampler), and pan.
  - **Two-tier OGG pipeline:** Small SEs (`<= 256 KB`) are cached in memory (`se_cache_`, LRU) and decoded with `stb_vorbis_open_memory` for zero-I/O replay. Large OGGs (BGM/BGS/ME `> 256 KB`) stream directly from `game.pak` / disk via `platform::locate_file()` + `stb_vorbis_open_file_section` (`32 KB` `setvbuf` buffer) on a **dedicated background streamer thread** (`kAudioStreamStackBytes = 256 KB`) that refills a lock-free SPSC PCM ring buffer (`32,768` stereo frames ≈ `128 KB` / `743 ms` per active stream). `AudioEngine::mix()` only copies pre-decoded `int16_t` samples from RAM (zero disk I/O or syscalls on the real-time audio callback), `stop()` immediately closes stopped streams outside `mu_`, and `play()` returns `bool` so JS transparently reloads any static SE evicted by `kMaxActiveSounds`.
- **[src/shim/*.js](../src/shim):**
  - **Responsibility:** Modular JS shims bundled & compiled as (`mv_00_bootstrap.c`) - environment stubs, minimal DOM, graphical bindings, lazy loaders, deterministic scene teardown, plain JSON saves, and Vita runtime optimizations. 
  - **Structure:** Load order comes from [src/shim/manifest.json](../src/shim/manifest.json); modules register their patches with the `MV` registry in [src/shim/registry.js](../src/shim/registry.js), which applies them per phase (`rpgcore`, `onload`) with per-patch feature flags.
  - **More**: See [docs/SHIMS.md](SHIMS.md) for the full reference.

## 4. Archive Formats

### Single-File Archive (`MVPAK001`)

Transferring thousands of individual files to a PS Vita over USB is very slow due to FAT32 per-file overhead. All prepared assets are packed into a single archive `game.pak`:

```text
Offset 0x00 (24-byte Header):
  [0..7]   char[8]   "MVPAK001"
  [8..11]  uint32_t  entry_count (little-endian)
  [12..15] uint32_t  reserved (0)
  [16..23] uint64_t  toc_offset

Offset 0x18 .. toc_offset:
  Raw concatenated file payloads

Offset toc_offset (Table of Contents):
  Repeated entry_count times:
    uint16_t  path_len
    char[]    utf8_relative_path
    uint64_t  payload_offset
    uint64_t  payload_size
```

- At startup, `platform::init()` reads the entire TOC in **one** `fread()` syscall and indexes it into an in-memory `std::unordered_map<std::string, PakEntry>`.
- Every read (`eval_file`, `XMLHttpRequest`, `ImageLoader`, `stb_vorbis`, `stb_truetype`) resolves transparently against `game.pak` via a mutex-guarded `fseeko`/`fread`, falling back to loose files on disk (used for `save/`).

### Pre-Decoded LZ4 Textures (`MVT2` & `MVTX` / `.mvtex`)

Decoding PNG files with `libpng` takes **300–450 ms** on Vita's 444 MHz ARM CPUб, making it extremely slow. Script `tools/bundle.py` pre-decodes existing PNG files into LZ4 `.mvtex` files:

- **`MVT2` (2058 textures — non-`system` folders):** 16-bit `RGB565` (opaque) or `RGBA4444` (transparent), cutting RAM & VRAM usage by **2×**, plus automatic **half-resolution (`0x100`)** downscaling on giant `> 1024 px` sheets (269 textures, **8×** smaller than 32-bit full-res):

  ```text
  Offset 0x00 (20-byte Header, little-endian <4sIIII):
    [0..3]   char[4]   "MVT2"
    [4..7]   uint32_t  phys_width       (actual stored texture width)
    [8..11]  uint32_t  phys_height      (actual stored texture height)
    [12..15] uint32_t  flags            (low byte: 1=RGB565, 2=RGBA4444; bit 0x100: half_res -> logical = 2x physical)
    [16..19] uint32_t  compressed_size

  Offset 0x14 .. 0x14 + compressed_size:
    Standard LZ4 raw block payload (decompresses to phys_width * phys_height * 2 bytes)
  ```

- **`MVTX` (16 textures — `img/system/`):** 32-bit `RGBA8888` to preserve crisp UI gradients:

  ```text
  Offset 0x00 (16-byte Header, little-endian <4sIII):
    [0..3]   char[4]   "MVTX"
    [4..7]   uint32_t  width
    [8..11]  uint32_t  height
    [12..15] uint32_t  compressed_size

  Offset 0x10 .. 0x10 + compressed_size:
    Standard LZ4 raw block payload (decompresses to width * height * 4 RGBA bytes)
  ```

- Decompresses at ~200–350 MB/s on Vita ARM (**~5–10 ms** per tileset vs ~400 ms for PNG).
- `Canvas2D::load_from_image_file()` checks for a sibling `.mvtex` first and transparently falls back to `.png` if absent.

## 5. Vita Performance Optimizations

### Runtime Configuration

All C++ memory, cache, and threading budgets live in `namespace mv_config` inside [src/native/vita_config.h](../src/native/vita_config.h) so the PS Vita's ~256 MB user RAM budget can be tuned in one place:

| Constant (`mv_config::*`) | Vita Value | Desktop Value | Purpose |
| :--- | :---: | :---: | :--- |
| `kVitaNewlibHeapBytes` | `104 MB` | — | `_newlib_heap_size_user` for C++ runtime, Canvas2D, audio, PAK |
| `kVitaMainThreadStackBytes` | `4 MB` | — | `sceUserMainThreadStackSize` |
| `kHermesHeapBytes` (`16 × 4 MB`) | `64 MB` | — | Dedicated `HermesHeap` memblock (`68 MB` with 4 MB alignment slack); `init == max` |
| `kVitaMaxCanvasCpuBytes` | `24 MB` | — | Auto-unloads file-backed CPU pixel buffers in `flush_loaded_images()` above this cap |
| `kMaxVramBytes` | `18 MB` | `64 MB` | LRU GPU texture cache cap in `Renderer` (leaves headroom for `vitaGL` + battle audio) |
| `kImageLoaderThreads` / `kImageLoaderStackBytes` | `2` / `256 KB` | `2` / `256 KB` | Async `.mvtex`/`.png` decode worker pool |
| `kSeCacheMaxTotalBytes` / `kSeCacheMaxEntries` | `2 MB` / `32` | `4 MB` / `48` | Small SE (`<= 256 KB`) in-memory OGG cache |
| `kAudioStreamBufBytes` | `32 KB` | `64 KB` | Per-stream `FILE*` stdio buffer for streamed BGM/BGS/ME (`> 256 KB`) via `stb_vorbis_open_file_section` |
| `kAudioStreamRingFrames` / `kAudioStreamStackBytes` | `32768` / `256 KB` | `32768` / `256 KB` | Lock-free SPSC PCM ring buffer (~128 KB / ~743 ms) filled by dedicated background streamer thread |
| `kStoppedAudioMaxBytes` | `0 B` | `8 MB` | Reclaims stopped large non-streamed audio buffers immediately on Vita |
| `kAudioBufferSamples` | `2048` | `1024` | SDL audio callback frame size (~46.4 ms on Vita) |
| `kGcJsHeapLimitMB` | `36 MB` | `36 MB` | Scene-change GC trigger on live JS heap (`__native.memoryConfig()`) |
| `kGcCanvasMapLimitMB` / `kGcCanvasUiLimitMB` | `20` / `28 MB` | `20` / `28 MB` | Scene-change GC trigger on mutable Canvas2D MB (`map` vs `UI`) |
| `kImageCacheKeepOthers` / `kImageCacheKeepTilesets` | `16` / `8` | `16` / `8` | Entries retained by `_trimImageCacheLRU()` before GC |
| `kImageCacheLimitPix` | `6 MPix` | `6 MPix` | `ImageCache.limit` cap in `memory.js` |

### Deterministic Memory & Resource Management

 - **Isolated Heap Partitioning:** `Newlib` (`104 MB`) and the dedicated `HermesHeap` memblock (`64 MB` usable / `68 MB` reserved) are separated via `--wrap=memalign`/`--wrap=free`, preventing `Canvas2D` allocations from fragmenting 4 MB-aligned HadesGC segments.
 - **Zero-Byte Lazy Canvas Allocation:** Newly created, resized, or fully cleared (`clearRect(0, 0, w, h)`) mutable canvases allocate **0 bytes** of CPU RAM and release any GPU texture until the first actual drawing call.
 - **Zero Texture Duplication:** Once `Renderer::sync_texture()` uploads a file-backed `.mvtex`/`.png` canvas to Vita VRAM, `Canvas2D::unload_cpu_pixels()` immediately frees its CPU pixel buffer. Unrendered file-backed images are also unloaded automatically above `kVitaMaxCanvasCpuBytes` (`24 MB`) and on scene transitions (`__native.canvasUnloadCpu()`). If evicted from the `18 MB` LRU VRAM cache or read by software `drawImage`/`getImageData`, `Canvas2D::ensure_pixels_loaded()` reloads transparently from `game.pak`.
 - **Smart Memory Management:** Before creating the next scene, destroys outgoing `Window` mutable bitmaps (`_windowBackSprite`, `_windowFrameSprite`, `_contents`), unloads unused file-backed CPU pixels, trims `ImageCache` LRU (keeping `img/system/` and the 8 most recent tilesets), and runs `__native.gc()` on battle/title transitions or when `memUsageMB > 36` or `canvasMB > 20 (map) / 28 (UI)`.
 - **Lazy Loading:** [Bundle script](../tools/bundle.py) splits `Troops.json` (221 files), `CommonEvents.json` (316 files), and heavy `MapXXX.json` event command lists (**6,125** files under `data/map_scripts/`). [Data/save module](../src/shim/mv/data_save.js) then serves them on-demand via bounded caches (4 maps, byte-budgeted map scripts & common events, 8 troops) and clears cached maps + collects garbage before loading a save.
 - **Chunked Plain-JSON Saves:** Patched `StorageManager` / `DataManager.saveGameWithoutRescue` streams plain UTF-8 JSON directly to disk in 32 KB chunks (`JsonEx.stringifyToFile` via `__native.writeOpen`/`writeChunk`/`writeClose`), avoiding both `LZString.compressToBase64()`'s HiddenClass exhaustion and Hermes's `JSON.stringify` `SmallVector<char16_t>` 4 MB realloc OOM.

### Gameplay, UI & Lighting Optimizations
 
 - **Direct GPU Tilemap:** Moves all tile rendering from JavaScript to pass-batched C++ native calls (`src/native/mv/tilemap_renderer.cpp`), keeping map rendering insanely fast.
 - **Batched GPU Sprite Rendering:** Packs `Sprite`, `TilingSprite`, and `_blendColor` passes from `src/shim/core/pixi.js` into a reusable `Float32Array` (15 floats/sprite) and submits them in a single JSI call (`__native.renderSpriteBatch` → `src/native/mv/sprite_renderer.cpp`), merging consecutive same-texture / same-blendMode axis-aligned sprites into one `SDL_RenderGeometry` draw call while preserving exact z-order.
 - **Native Lighting:** Replaces `TerraxLighting` heavy `866×630` software lightmask with a `204×156` GPU render target.
 - **GPU Window Updates:** Replaces software canvas window background tiling with a GPU-scaled rendering, saving ~10–15 MB of Canvas2D RAM in battle.
 - **Pathfinding Fix:** Builds a 1-shot O(1) spatial hash (`_fastOcc`) of non-through events for `Game_Character.findDirectionTo()` / `Game_Map.eventsXyNt()`, caps `Game_Event.searchLimit` at `8`, and adds a brief blocked chase cooldown, eliminating freezes when guards chase the player on 300+ event maps.
 - **Incremental Map Refresh:** Tracks which switches and variables actually changed (using closure-scoped dependency maps so `JsonEx.stringify($gameMap)` never serializes them) and only refreshes dependent events.
 - **Dense Map Event & Sprite Culling:**
   - Short-circuits `YEP_EventChasePlayer` (`updateSelfMovement`/`updateAlert`) on fixed non-chasing events and restores vanilla `Game_CharacterBase.updateMove`.
   - Off-screen and invisible-trigger `Sprite_Character` updates are skipped, stationary visible sprites inline `screenX`/`screenY` on non-looping maps and stagger full updates, lazy `Sprite_Picture` allocation creates picture sprites on-demand instead of 100 upfront, `Tilemap._sortChildren` is throttled to every 8th frame.
   - Staggers distant events, stationary fixed props on 100+ event maps, parallel map events, and non-dash parallel common events.
 - **Real-Time Movement Compensation:** Scales `Game_CharacterBase.distancePerFrame` and `animationWait` smoothly by delta time so walking and enemy movement run at real-time speed even on heavy maps without fixed-timestep spiral-of-death.
 - **Boot Fast Path:**
   - `global.eval` literal fast-path (`true`/`false`/`null`/`undefined`/numbers) in [env.js](../src/shim/core/env.js) and AOT `YEP_MainMenuManager` `eval()` removal in [tools/js_patch.py](../tools/js_patch.py).
   - `VE_BasicModule` script discovery via `document.currentScript` and `document.getElementsByTagName('script')`.
   - `Archeia_Steamworks`, `OrangeGreenworks`, and `physical_attack_animation` disabled at compile time.
   - `MrTS_DarkRoomCovers`, `VE_FogAndOverlay`, `FilterController.updateTKMfilters()`, and software menu background Gaussian `Bitmap.blur` disabled on Vita while preserving plugin commands/variables.
   - `YEP_KeyboardConfig` boot-time scan over all 316 common events skipped (~9 s boot speedup).
   - `movies/intro.webm` skipped via `Graphics.playVideo` / `Graphics.isVideoPlaying` stubs.

## 6. Controls Mapping

- **D-Pad / Left Stick:**
  - **Desktop Key:** Arrow Keys
  - **RPG Maker MV Action:** Move / Navigate
- **Cross (×):**
  - **Desktop Key:** `Z` / `Enter` / `Space`
  - **RPG Maker MV Action:** Confirm / Interact
- **Circle (○):**
  - **Desktop Key:** `X`
  - **RPG Maker MV Action:** Cancel / Back
- **Triangle (△) / Start:**
  - **Desktop Key:** `Escape`
  - **RPG Maker MV Action:** Menu
- **Square (□):**
  - **Desktop Key:** `Shift`
  - **RPG Maker MV Action:** Dash
- **L / R:**
  - **Desktop Key:** `PageUp` / `PageDown`
  - **RPG Maker MV Action:** Page Up / Page Down
- **Select:**
  - **Desktop Key:** `F5`
  - **RPG Maker MV Action:** Quick-Save Screen (Debug)
