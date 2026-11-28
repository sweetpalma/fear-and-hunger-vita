# Architecture — Fear & Hunger PS Vita Port (Static Hermes AOT Runtime)

## 1. Design Goals & Rationale

*Fear & Hunger* is built on **RPG Maker MV** (NW.js / Chromium + PixiJS v4.5.4 + 48 active JavaScript plugins, including complex combat/UI/lighting plugins such as `Olivia_OctoBattle`, `YEP_BattleEngineCore`, `YEP_DamageCore`, `YEP_OptionsCore`, and `TerraxLighting`).

### Why Static Hermes AOT + Native C++ Runtime?
| Approach | Pros | Cons |
|---|---|---|
| **Chromium / NW.js on Vita** | Full browser API | Impossible — PS Vita has a quad-core ARM Cortex-A9 @ 444 MHz and ~256 MB usable RAM. |
| **Full Native Rewrite (C++ / Godot / Lua)** | Lowest RAM & max FPS | Reimplementing 46+ plugins + hundreds of `eval()` formulas in `Troops.json` & `CommonEvents.json` is massive and error-prone. |
| **Interpreted JS (QuickJS)** | Easy to embed | Too slow on Vita's 444 MHz ARM CPU for dense RPG Maker MV maps (150–328 events). |
| **Static Hermes AOT + Native C++/SDL2 Runtime (Chosen)** | Compiles the bootstrap shim, MV core, and all 46 enabled plugins ahead-of-time into native ARMv7 C code (`55/55` AOT units) with no JIT/RWX required; skips 1.2 MB `pixi.js` & WebGL overhead by rendering natively on GPU in C++. | Requires explicit lexical `eval()` → `new Function()` patches and a focused DOM/Canvas2D/PIXI/Audio shim. |

---

## 2. High-Level System Architecture

```mermaid
flowchart TD
    subgraph Game["Fear & Hunger JS (55 AOT C Units via shermes)"]
        Shim["Modular Shim (src/shim/01..06)<br/>DOM / XHR / PIXI v4 / WebAudio / Vita Optimizations"]
        RPG["rpg_core..rpg_windows.js + 46 Enabled Plugins"]
        Data["Lazy $dataTroops / $dataCommonEvents + Maps"]
    end

    subgraph Native["C++17 Native Runtime (src/)"]
        Hermes["Static Hermes VM & JSI Bindings<br/>(src/hermes/)"]
        Loader["2-Thread Async ImageLoader<br/>(src/image_loader.cpp)"]
        C2D["Canvas2D Surface (src/canvas2d.cpp)<br/>LZ4 .fhtex + libpng/stb_image + stb_truetype"]
        Tile["Direct GPU TilemapRenderer<br/>(src/tilemap_renderer.cpp)"]
        Ren["Hardware 2D Renderer (src/renderer.cpp)<br/>SDL2/vitaGL + 24 MB LRU VRAM Cache"]
        Aud["Audio Mixer (src/audio.cpp)<br/>SDL_Audio + stb_vorbis"]
        VFS["Platform & FHPAK001 VFS (src/platform.cpp)"]
    end

    subgraph OS["Target Platforms"]
        Mac["macOS (SDL2 Metal/OpenGL + Headless Mode)"]
        Vita["PS Vita (VitaSDK + SDL2/vitaGL + sceCtrl + sceAudio)"]
    end

    RPG --> Shim
    Data --> Shim
    Shim --> Hermes
    Hermes --> Loader
    Hermes --> C2D
    Hermes --> Tile
    Hermes --> Ren
    Hermes --> Aud
    Hermes --> VFS
    Loader --> C2D
    Loader --> VFS
    C2D --> Ren
    Tile --> Ren
    Ren --> Mac
    Ren --> Vita
    Aud --> Mac
    Aud --> Vita
    VFS --> Mac
    VFS --> Vita
```

---

## 3. Component Breakdown

| File | Responsibility |
|---|---|
| [src/main.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/main.cpp) | Entry point, Vita stack/heap declarations (`4 MB` stack, `120 MB` newlib heap), dedicated pre-`vitaGL` **48 MB `HermesHeap`** `sceKernelAllocMemBlock` pool (`--wrap=memalign`/`--wrap=free`), SDL2 window & input loop (keyboard + Vita buttons & left analog stick + `Select`/`F5` quick-save), and headless verification mode (`--headless --frames N --dump-frame`). |
| [src/platform.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/platform.cpp) | Cross-platform paths, Vita clock boost (`444/222/222/166 MHz`), `ux0:data/fearandhunger/debug.log` flushed logger, and **FHPAK001** single-file virtual archive loader (single-read TOC). |
| [src/hermes/runtime.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/runtime.cpp) | Static Hermes VM lifecycle (`24 MB` init / `48 MB` max Vita GC heap inside the isolated `HermesHeap` pool), AOT `SHUnit` lookup/execution (`fh_find_aot_unit`), deferred top-level script queue, frame tick, and async image completion flush. |
| [src/hermes/bindings_*.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/bindings_internal.h) | Modular JSI host bindings split across `bindings_fs.cpp`, `bindings_canvas.cpp`, `bindings_render.cpp`, and `bindings_audio.cpp`. |
| [src/image_loader.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/image_loader.cpp) | 2-thread `pthread` worker pool (256 KB stack per worker) that reads and decodes `.fhtex`/`.png` images on Vita's 2 idle CPU cores without blocking the main thread. |
| [src/canvas2d.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/canvas2d.cpp) | Lazy-allocated Canvas2D (0 bytes for empty/cleared mutable canvases), on-demand reloadable file-backed surfaces (`unload_cpu_pixels()` / `ensure_pixels_loaded()`), zero-dependency **LZ4 `FHT2` (16-bit/half-res) & `FHTX` (32-bit)** decoder (`~30×` faster than `libpng`), in-place `adjust_tone()`, `libpng`/`stb_image` fallback, and `stb_truetype` (`Eczar-Regular.ttf`) using CSS em-square scaling (`stbtt_ScaleForMappingEmToPixels`). |
| [src/tilemap_renderer.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/tilemap_renderer.cpp) | Direct GPU `Tilemap` renderer drawing visible `18×14` lower/upper layers, autotiles (`A1`–`A4` with water/waterfall animations), table edges, and shadows straight from tileset GPU textures (`8×` faster than software canvas tilemap). |
| [src/renderer.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/renderer.cpp) | Hardware-accelerated `SDL_Renderer` (`816×624` logical resolution scaled to Vita's `960×544`). Uploads partial dirty rects via `SDL_UpdateTexture`, supports 16-bit `RGB565`/`RGBA4444` and half-res `FHT2` textures, immediately drops CPU pixel buffers of file-backed images after GPU upload, enforces a **24 MB LRU VRAM cache** on Vita with OOM eviction retry, and renders via a 1:1 `816×624` target texture. |
| [src/audio.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/audio.cpp) | Thread-safe 44.1 kHz stereo `SDL_Audio` mixer decoding Ogg Vorbis via `stb_vorbis` with per-sound loop, volume, pitch, and pan. |
| [src/shim/01_env.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/01_env.js) .. [06_runtime_loop.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/06_runtime_loop.js) | Modular JS shim bundled & AOT-compiled as unit #0 (`fh_00_bootstrap.c`): environment/XHR/Node stubs, async `Image`/`Canvas2D`, minimal DOM, native-backed PIXI v4 scene graph + GPU `Tilemap` bridge, `WebAudio` hook, lazy DB & map-script loaders, deterministic scene teardown, plain-JSON `StorageManager`, and Vita runtime optimizations. See [docs/SHIMS.md](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docs/SHIMS.md) for the full reference. |

---

## 4. Archive & Fast Texture Formats (`FHPAK001` + `FHT2` / `FHTX`)

### Single-File Archive (`FHPAK001`)
Transferring thousands of individual files to a PS Vita over FTP/USB is very slow due to FAT32/exFAT per-file overhead. All prepared assets are packed into a single archive (`game.pak`, **469 MB**, **9,471** entries):

```text
Offset 0x00 (24-byte Header):
  [0..7]   char[8]   "FHPAK001"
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

### Pre-Decoded LZ4 Textures (`FHT2` & `FHTX` / `.fhtex`)
Decoding PNGs with `libpng` takes **300–450 ms** on Vita's 444 MHz ARM CPU and consumes 4 bytes/pixel in RAM & VRAM. `tools/bundle.py` pre-decodes all **2,074** PNGs into LZ4 HC-compressed `.fhtex` files (`store_size=False`):

- **`FHT2` (2,058 textures — all non-`system` folders):** 16-bit `RGB565` (opaque) or `RGBA4444` (transparent), cutting RAM & VRAM usage by **2×**, plus automatic **half-resolution (`0x100`)** downscaling on giant `> 1024 px` sheets in `sv_actors`, `pictures`, and `enemies` (269 textures, **8×** smaller than 32-bit full-res):
  ```text
  Offset 0x00 (20-byte Header, little-endian <4sIIII):
    [0..3]   char[4]   "FHT2"
    [4..7]   uint32_t  phys_width       (actual stored texture width)
    [8..11]  uint32_t  phys_height      (actual stored texture height)
    [12..15] uint32_t  flags            (low byte: 1=RGB565, 2=RGBA4444; bit 0x100: half_res -> logical = 2x physical)
    [16..19] uint32_t  compressed_size

  Offset 0x14 .. 0x14 + compressed_size:
    Standard LZ4 raw block payload (decompresses to phys_width * phys_height * 2 bytes)
  ```
- **`FHTX` (16 textures — `img/system/`):** 32-bit `RGBA8888` to preserve crisp UI windowskin gradients:
  ```text
  Offset 0x00 (16-byte Header, little-endian <4sIII):
    [0..3]   char[4]   "FHTX"
    [4..7]   uint32_t  width
    [8..11]  uint32_t  height
    [12..15] uint32_t  compressed_size

  Offset 0x10 .. 0x10 + compressed_size:
    Standard LZ4 raw block payload (decompresses to width * height * 4 RGBA bytes)
  ```

- Decompresses at ~200–350 MB/s on Vita ARM (**~5–10 ms** per tileset vs ~400 ms for PNG).
- `Canvas2D::load_from_image_file()` checks for a sibling `.fhtex` first and transparently falls back to `.png` if absent.

---

## 5. PS Vita Performance & Compatibility Optimizations

### 5.1 Deterministic Memory & Resource Management
1. **Isolated Heap Partitioning:** `sceUserMainThreadStackSize = 4 MB`, `_newlib_heap_size_user = 120 MB`, and a dedicated **48 MB `HermesHeap`** OS memblock (`sceKernelAllocMemBlock`, allocated at the very start of `main()` before `vitaGL`/SDL2) intercepted via `-Wl,--wrap=memalign -Wl,--wrap=free` for 4 MB-aligned HadesGC segments (`24 MB` init / `48 MB` max). Completely prevents `Canvas2D` allocations from fragmenting Hermes GC segments.
2. **Zero-Byte Lazy `Canvas2D` Allocation:** Newly created, resized, or fully cleared (`clearRect(0, 0, w, h)`) mutable canvases allocate **0 bytes** of CPU RAM and release any GPU texture until the first actual drawing call.
3. **Zero CPU/GPU Texture Duplication:** Once `Renderer::sync_texture()` uploads a file-backed `.fhtex`/`.png` canvas to Vita VRAM, `Canvas2D::unload_cpu_pixels()` immediately frees its CPU pixel buffer. If a texture is ever evicted from the **24 MB LRU VRAM cache** or read by software `drawImage`/`getImageData`, `Canvas2D::ensure_pixels_loaded()` reloads it transparently from `game.pak`.
4. **Deterministic Scene Teardown (`SceneManager.changeScene`):** Before creating the next scene, destroys outgoing `Window` mutable bitmaps (`_windowBackSprite`, `_windowFrameSprite`, `_contents`), trims `ImageCache` LRU (keeping `img/system/` and the 8 most recent tilesets), and triggers `__native.gc()`.
5. **No `Bitmap` Pixel Duplication:** `Bitmap.prototype.blt` / `bltImage` draw directly from `source.__canvas || source._image`, `Bitmap.prototype.adjustTone` runs in-place in C++ (`__native.canvasAdjustTone`), and `Bitmap.prototype._createCanvas` frees `this._image` immediately after copying while updating `this.__baseTexture` in place.
6. **Lazy Database & Map Script Loading:** [bundle.py](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/tools/bundle.py) splits `Troops.json` (221 files), `CommonEvents.json` (316 files), and heavy `MapXXX.json` event command lists (**6,125** files under `data/map_scripts/`). [06_runtime_loop.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/06_runtime_loop.js) serves them on-demand via bounded LRU caches (4 maps, 96 map event scripts, 8 troops, 128 common events), keeping Hermes JS heap around **10–16 MB**.
7. **Plain-JSON Local Saves:** `StorageManager` writes plain UTF-8 JSON instead of `LZString.compressToBase64()` (which inserts 100k+ dynamic keys into a JS dictionary and exhausts Hermes's HiddenClass/SymbolID table), while transparently loading legacy LZString `.rpgsave` files and caching `DataManager.loadGlobalInfo()`.

### 5.2 Gameplay & Frame-Rate Optimizations
1. **Direct GPU Tilemap:** Moves all tile/autotile/shadow rendering from JS/Canvas2D to C++ GPU quads (`src/tilemap_renderer.cpp`), cutting render time from ~35 ms down to **~4–6 ms**.
2. **Incremental `Game_Map.refresh()`:** Tracks which switches/variables actually changed (using closure-scoped dependency maps so `JsonEx.stringify($gameMap)` never serializes them) and only refreshes dependent events.
3. **Viewport Culling & Staggered Parallel Updates:** Off-screen `Sprite_Character` updates and renders are skipped; lazy `Sprite_Picture` allocation creates picture sprites on-demand instead of 100 upfront; `Tilemap._sortChildren` is throttled to every 8th frame; distant events, parallel map events, and non-dash parallel common events are staggered.
4. **1.0× Real-Time Movement Compensation:** Scales `Game_CharacterBase.distancePerFrame` and `animationWait` smoothly by `dt / 16.67ms` (clamped `1.0–2.2×`) so walking and enemy movement run at real-time speed even on heavy maps without fixed-timestep spiral-of-death.
5. **RPG Maker MV & Plugin Quirks:**
   - `VE_BasicModule` script discovery via `document.currentScript` and `document.getElementsByTagName('script')`.
   - `Archeia_Steamworks`, `OrangeGreenworks`, and `physical_attack_animation` disabled at bundle/compile time.
   - `TerraxLighting` software lightmask, `MrTS_DarkRoomCovers`, `VE_FogAndOverlay`, and software menu background Gaussian `Bitmap.blur` disabled on Vita while preserving plugin commands/variables.
   - `YEP_KeyboardConfig` boot-time scan over all 316 common events skipped (~9 s boot speedup).
   - `movies/intro.webm` skipped via `Graphics.playVideo` / `Graphics.isVideoPlaying` stubs.

---

## 6. Controls Mapping

| PS Vita Input | Desktop Key | RPG Maker MV Action |
|---|---|---|
| D-Pad / Left Stick | Arrow Keys | Move / Navigate |
| Cross (×) | `Z` / `Enter` / `Space` | Confirm / Interact |
| Circle (○) | `X` | Cancel / Back |
| Triangle (△) / Start | `Escape` | Menu |
| Square (□) | `Shift` | Dash |
| L / R | `PageUp` / `PageDown` | Page Up / Page Down |
| Select | `F5` | Quick-Save Screen (Debug) |
