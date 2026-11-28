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
| [src/main.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/main.cpp) | Entry point, Vita stack/heap declarations (`4 MB` stack, `180 MB` newlib heap), SDL2 window & input loop (keyboard + Vita buttons & left analog stick), headless verification mode (`--headless --frames N --dump-frame`). |
| [src/platform.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/platform.cpp) | Cross-platform paths, Vita clock boost (`444/222/222/166 MHz`), `ux0:data/fearandhunger/debug.log` flushed logger, and **FHPAK001** single-file virtual archive loader (single-read TOC). |
| [src/hermes/runtime.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/runtime.cpp) | Static Hermes VM lifecycle (`96 MB` Vita GC heap cap), AOT `SHUnit` lookup/execution (`fh_find_aot_unit`), deferred top-level script queue, frame tick, and async image completion flush. |
| [src/hermes/bindings_*.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/hermes/bindings_internal.h) | Modular JSI host bindings split across `bindings_fs.cpp`, `bindings_canvas.cpp`, `bindings_render.cpp`, and `bindings_audio.cpp`. |
| [src/image_loader.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/image_loader.cpp) | 2-thread `pthread` worker pool (256 KB stack per worker) that reads and decodes `.fhtex`/`.png` images on Vita's 2 idle CPU cores without blocking the main thread. |
| [src/canvas2d.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/canvas2d.cpp) | RGBA8888 software Canvas2D with dirty-rect tracking, zero-dependency **LZ4 `.fhtex`** decoder (`~30×` faster than `libpng`), `libpng`/`stb_image` fallback, and `stb_truetype` (`Eczar-Regular.ttf`) using CSS em-square scaling (`stbtt_ScaleForMappingEmToPixels`). |
| [src/tilemap_renderer.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/tilemap_renderer.cpp) | Direct GPU `Tilemap` renderer drawing visible `18×14` lower/upper layers, autotiles (`A1`–`A4` with water/waterfall animations), table edges, and shadows straight from tileset GPU textures (`8×` faster than software canvas tilemap). |
| [src/renderer.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/renderer.cpp) | Hardware-accelerated `SDL_Renderer` (`816×624` logical resolution scaled to Vita's `960×544`). Uploads partial dirty rects via `SDL_UpdateTexture`, enforces a **24 MB LRU VRAM cache** on Vita with OOM eviction retry, and supports an optional 1:1 `816×624` target texture with automatic driver fallback. |
| [src/audio.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/audio.cpp) | Thread-safe 44.1 kHz stereo `SDL_Audio` mixer decoding Ogg Vorbis via `stb_vorbis` with per-sound loop, volume, pitch, and pan. |
| [src/shim/01_env.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/01_env.js) .. [06_runtime_loop.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/06_runtime_loop.js) | Modular JS shim bundled & AOT-compiled as unit #0 (`fh_00_bootstrap.c`): environment/XHR/Node stubs, async `Image`/`Canvas2D`, minimal DOM, native-backed PIXI v4 scene graph + GPU `Tilemap` bridge, `WebAudio` hook, lazy DB loaders, smart LRU `ImageCache`, and Vita runtime optimizations. |

---

## 4. Archive & Fast Texture Formats (`FHPAK001` + `FHTX`)

### Single-File Archive (`FHPAK001`)
Transferring 3,300+ individual files to a PS Vita over FTP/USB is very slow due to FAT32/exFAT per-file overhead. All prepared assets are packed into a single archive (`game.pak`, **810 MB**, 3,346 entries):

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

- At startup, `platform::init()` reads the entire TOC in **one** `fread()` syscall and indexes it into an in-memory `std::unordered_map<std::string, PakEntry>` (~200 KB).
- Every read (`eval_file`, `XMLHttpRequest`, `ImageLoader`, `stb_vorbis`, `stb_truetype`) resolves transparently against `game.pak` via a mutex-guarded `fseeko`/`fread`, falling back to loose files on disk (used for `save/`).

### Pre-Decoded LZ4 Textures (`FHTX` / `.fhtex`)
Decoding a `768×768` PNG with `libpng` takes **300–450 ms** on Vita's 444 MHz ARM CPU. To eliminate map-transition stalls, `tools/bundle.py` pre-decodes 1,705 hot PNGs into raw RGBA compressed with LZ4 HC (`store_size=False`):

```text
Offset 0x00 (16-byte Header):
  [0..3]   char[4]   "FHTX"
  [4..7]   uint32_t  width
  [8..11]  uint32_t  height
  [12..15] uint32_t  compressed_size

Offset 0x10 .. 0x10 + compressed_size:
  Standard LZ4 raw block payload (decompresses to width * height * 4 RGBA bytes)
```

- Decompresses at ~200–350 MB/s on Vita ARM (**~10 ms** per `768×768` tileset vs ~400 ms for PNG).
- `Canvas2D::load_from_image_file()` checks for a sibling `.fhtex` first and transparently falls back to `.png` if absent.

---

## 5. PS Vita Performance & Compatibility Optimizations

### 5.1 Memory & Stability
1. **Stack & Heap Partitioning:** `sceUserMainThreadStackSize = 4 MB`, `_newlib_heap_size_user = 180 MB`, Hermes GC heap capped at `96 MB`, and Vita GPU texture cache capped at `24 MB` LRU with pre-evict & retry on `SDL_CreateTexture` OOM.
2. **Lazy Database Loading:** [bundle.py](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/tools/bundle.py) splits `Troops.json` (12.5 MB → 221 files) and `CommonEvents.json` (5.75 MB → 316 files). [06_runtime_loop.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/06_runtime_loop.js) serves them on-demand via LRU caches, keeping Hermes JS heap around **10–16 MB** in gameplay.
3. **Smart LRU Image Cache:** `ImageCache.limit = 6 MPix` (~24 MB) with immediate native `Canvas2D` destruction on eviction. Scene transitions only trim LRU entries when canvas memory exceeds 28 MB (keeping `img/system/`, active tilesets, and player sheets cached across menus, battles, and rooms sharing tilesets).

### 5.2 Gameplay & Frame-Rate Optimizations
1. **Direct GPU Tilemap:** Moves all tile/autotile/shadow rendering from JS/Canvas2D to C++ GPU quads (`src/tilemap_renderer.cpp`), cutting render time from ~35 ms down to **~4–6 ms**.
2. **Incremental `Game_Map.refresh()`:** Tracks which switches/variables actually changed and only refreshes events whose page conditions depend on them (eliminating 70+ ms refresh storms on 150–328 event maps).
3. **Viewport Culling & Staggered Parallel Updates:** Off-screen `Sprite_Character` updates and renders are skipped; distant events, parallel map events, and non-dash parallel common events are staggered; empty `Sprite_Picture` slots fast-path out.
4. **1.0× Real-Time Movement Compensation:** Scales `Game_CharacterBase.distancePerFrame` and `animationWait` smoothly by `dt / 16.67ms` (clamped `1.0–2.2×`) so walking and enemy movement run at real-time speed even on heavy maps (~35–42 FPS) without fixed-timestep spiral-of-death.
5. **RPG Maker MV & Plugin Quirks:**
   - `VE_BasicModule` script discovery via `document.currentScript` and `document.getElementsByTagName('script')`.
   - `Archeia_Steamworks`, `OrangeGreenworks`, and `physical_attack_animation` disabled at bundle/compile time.
   - `TerraxLighting` software lightmask disabled on Vita while keeping plugin commands/variables intact.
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
