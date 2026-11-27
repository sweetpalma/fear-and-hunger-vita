# Architecture — Fear & Hunger PS Vita Port (QuickJS Native Runtime)

## 1. Design Goals & Rationale

*Fear & Hunger* is built on **RPG Maker MV** (NW.js / Chromium + PixiJS v4.5.4 + 48 active JavaScript plugins, including complex combat/UI/lighting plugins such as `Olivia_OctoBattle`, `YEP_BattleEngineCore`, `YEP_DamageCore`, `YEP_OptionsCore`, and `TerraxLighting`).

### Why Embedded QuickJS + Native C++ Shim?
| Approach | Pros | Cons |
|---|---|---|
| **Chromium / NW.js on Vita** | Full browser API | Impossible — PS Vita has a quad-core ARM Cortex-A9 @ 444 MHz and ~256 MB usable RAM. |
| **Full Native Rewrite (C++ / Godot / Lua)** | Lowest RAM & max FPS | Reimplementing 48 plugins + hundreds of `eval()` formulas in `Troops.json` & `CommonEvents.json` is massive and error-prone. |
| **Embedded QuickJS + Native C++/SDL2 Runtime (Chosen)** | Executes original `rpg_*.js` and all game plugins unmodified; skips 1.2 MB `pixi.js` & WebGL overhead by rendering natively in C++. | Requires a focused DOM/Canvas2D/PIXI/Audio shim and Vita-specific memory optimizations. |

---

## 2. High-Level System Architecture

```mermaid
flowchart TD
    subgraph Game["Fear & Hunger JS (Unmodified Core + Plugins)"]
        RPG["rpg_core..rpg_windows.js + 47 Plugins"]
        Data["Lazy $dataTroops / $dataCommonEvents + Maps"]
    end

    subgraph Shim["JS Compatibility Layer (src/shim/bootstrap.js)"]
        DOM["DOM / XHR / localStorage / RegExp.$1..$9"]
        PIXI["Lightweight PIXI v4 Scene Graph"]
        AudioShim["WebAudio Shim"]
    end

    subgraph Native["C++17 Native Runtime (src/)"]
        QJS["QuickJS-NG (js_runtime.cpp)"]
        C2D["Canvas2D Software Surface (canvas2d.cpp)<br/>stb_image + stb_truetype"]
        Ren["Hardware 2D Renderer (renderer.cpp)<br/>SDL2 + 64 MB LRU VRAM Cache"]
        Aud["Audio Mixer (audio.cpp)<br/>SDL_Audio + stb_vorbis"]
        VFS["Platform & FHPAK001 VFS (platform.cpp)"]
    end

    subgraph OS["Target Platforms"]
        Mac["macOS (SDL2 Metal/OpenGL + Headless Mode)"]
        Vita["PS Vita (VitaSDK + SDL2/vitaGL + sceCtrl + sceAudio)"]
    end

    RPG --> DOM
    RPG --> PIXI
    RPG --> AudioShim
    Data --> DOM
    DOM --> QJS
    PIXI --> QJS
    AudioShim --> QJS
    QJS --> C2D
    QJS --> Ren
    QJS --> Aud
    QJS --> VFS
    C2D --> Ren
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
| [src/main.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/main.cpp) | Entry point, Vita stack/heap declarations, SDL2 window & input loop (keyboard + Vita buttons & left analog stick), headless verification mode (`--headless --frames N --dump-frame`). |
| [src/platform.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/platform.cpp) | Cross-platform paths, Vita clock boost (`444/222/222/166 MHz`), `ux0:data/fearandhunger/debug.log` flushed logger, and **FHPAK001** single-file virtual archive loader. |
| [src/js_runtime.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/js_runtime.cpp) | `quickjs-ng` lifecycle (`JS_NewRuntime3` with Vita hardware RNG), memory/stack caps, and `__native.*` bindings (FS, Canvas2D, Renderer, Audio, GC/memory stats). |
| [src/canvas2d.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/canvas2d.cpp) | RGBA8888 software Canvas2D implementation backed by `stb_image` (PNG/JPG) and `stb_truetype` (`Eczar-Regular.ttf`). Supports `fillRect`, `clearRect`, `drawImage`, linear/radial gradients, circle fills, `getImageData`/`putImageData`, `globalAlpha`, and composite modes (`source-over`, `copy`, `destination-out`, `source-atop`, `lighter`, `multiply`, `screen`) used by `Bitmap` and `TerraxLighting`. |
| [src/renderer.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/renderer.cpp) | Hardware-accelerated `SDL_Renderer` (816×624 logical resolution scaled cleanly to Vita's 960×544 screen). Syncs dirty `Canvas2D` surfaces by version number into `SDL_Texture`s with a **64 MB LRU eviction budget** to stay safely inside the Vita's 128 MB VRAM. Also supports a headless software framebuffer with BMP frame dumps. |
| [src/audio.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/audio.cpp) | Thread-safe 44.1 kHz stereo `SDL_Audio` mixer decoding Ogg Vorbis via `stb_vorbis` with per-sound loop, volume, pitch, and pan. |
| [src/shim/bootstrap.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/bootstrap.js) | JS-side HTML5/DOM/XHR/Node `require()` shim, `RegExp.$1..$9` polyfill, native-backed `PIXI` v4 scene graph (`Container`, `Sprite`, `TilingSprite`, `Graphics`, `Texture`, `RenderTexture`), `WebAudio` hook, and lazy `$dataTroops` / `$dataCommonEvents` loaders. |

---

## 4. Single-File Archive Format (`FHPAK001`)

Transferring 2,800+ individual game files to a PS Vita over FTP/USB is very slow due to FAT32/exFAT per-file overhead. To solve both transfer speed and runtime I/O latency, all prepared assets are packed into a single uncompressed archive (`game.pak`):

```text
Offset 0x00 (24-byte Header):
  [0..7]   char[8]   "FHPAK001"
  [8..11]  uint32_t  entry_count (little-endian)
  [12..15] uint32_t  reserved (0)
  [16..23] uint64_t  toc_offset

Offset 0x18 .. toc_offset:
  Raw concatenated file payloads (zero CPU decompression overhead; PNG/OGG are already compressed)

Offset toc_offset (Table of Contents):
  Repeated entry_count times:
    uint16_t  path_len
    char[]    utf8_relative_path (e.g. "data/System.json", "img/titles1/Title.png")
    uint64_t  payload_offset
    uint64_t  payload_size
```

- At startup, `platform::init()` auto-mounts `ux0:data/fearandhunger/game.pak` (or `build/game.pak` on macOS) and builds an in-memory `std::unordered_map<std::string, PakEntry>` (~200 KB).
- Every read (`eval_file`, `XMLHttpRequest`, `stbi_load`, `stb_vorbis`, `stb_truetype`) resolves transparently against `game.pak` via a mutex-guarded `fseeko`/`fread`, falling back to loose files on disk (used for `save/`).

---

## 5. PS Vita & RPG Maker MV Findings (Bugs Diagnosed & Solved)

### 5.1 Vita Hardware & Toolchain Constraints
1. **256 KB Default Main Thread Stack (`C2-12828-1` crash):**
   - Vita's default main thread stack is only 256 KB, which QuickJS immediately overflowed while parsing `rpg_core.js` / `Olivia_OctoBattle.js`.
   - **Fix:** Declared `unsigned int sceUserMainThreadStackSize = 4 * 1024 * 1024;` in [main.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/main.cpp) and capped QuickJS's JS stack at `1.5 MB`.
2. **Newlib Heap vs. GXM/VRAM Balance:**
   - Declared `int _newlib_heap_size_user = 180 * 1024 * 1024;` and capped QuickJS at `150 MB` on Vita, leaving ~80+ MB of main RAM + 128 MB VRAM available for `SDL2`/`SceGxm`.
3. **QuickJS-NG `JS_NewRuntime()` Returning `NULL`:**
   - `quickjs-ng`'s `JS_NewRuntime3()` calls `js_random_bytes()` (expecting `/dev/urandom` or `getrandom()`), which fails on PS Vita.
   - **Fix:** Passed a custom `random_bytes` callback to `JS_NewRuntime3()` backed by `sceKernelGetRandomNumber()`.
4. **Boot-Time OOM in `Scene_Boot` (128.9 MB → 22.4 MB):**
   - Parsing monolithic `Troops.json` (12.5 MB, 250,210 event command objects) and `CommonEvents.json` (5.75 MB, 111,001 command objects) at boot expanded the QuickJS heap from **5.4 MB to 128.9 MB**, causing an OOM stall on Vita.
   - **Fix:** [prep_assets.py](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/tools/prep_assets.py) splits `Troops.json` into 221 per-troop files and `CommonEvents.json` into 316 per-event files. [bootstrap.js](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/shim/bootstrap.js) wraps `$dataTroops` (LRU of 8) and `$dataCommonEvents` (per-event `.list` getter, LRU of 16) transparently — slashing JS heap at `Scene_Title` by **83% (to 22.4 MB)**.

### 5.2 RPG Maker MV / Plugin Compatibility Findings
1. **Yanfly `RegExp.$1..$9` Statics:** QuickJS does not implement legacy non-standard `RegExp.$1..$9`, which `YEP_ItemSynthesis` and other Yanfly plugins rely on heavily. Polyfilled in `bootstrap.js` by wrapping `RegExp.prototype.exec`, `RegExp.prototype.test`, and `String.prototype.match`.
2. **`VE_BasicModule` Script Discovery:** Uses `document.currentScript` and `document.getElementsByTagName('script')` to determine its own filename for `PluginManager.parameters()`. Tracked in `document.body.appendChild`.
3. **Original Game Plugin Bug (`physical_attack_animation.js`):** Line 59 runs `eval(String(parameters))` (`eval("[object Object]")`), throwing a `SyntaxError` in any JS engine. Browsers only fire `<script>.onerror` on missing files, not runtime exceptions — matching that behavior in `bootstrap.js` prevents `PluginManager.checkErrors()` from halting boot.
4. **Font Loading & `PIXI.Graphics` Shadowing:** `Graphics.isFontLoaded()` compares `measureText` widths across CSS font families. Since `Eczar-Regular.ttf` is preloaded natively, `global.Graphics.isFontLoaded` is overridden to return `true` (ensuring `global.Graphics` is referenced rather than the local `PIXI.Graphics` constructor).
5. **PIXI v4 Transform & Window Semantics:** `NativeRenderer.render()` calls `stage.updateTransform()` every frame (updating `Window`, `Tilemap`, and `Sprite` layouts); closed `Window` instances (`openness <= 0`) and zero-scale nodes are culled during traversal; `RenderTexture` exposes `baseTexture._canvasRenderTarget.canvas` for `Bitmap.snap(stage)`.
6. **Pre-Title Video (`intro.webm`):** Currently skipped via `Graphics.playVideo` / `Graphics.isVideoPlaying` stubs so boot proceeds cleanly to `Scene_Title`.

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
