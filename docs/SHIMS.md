# Shim Reference (Fear & Hunger Vita)

**Fear & Hunger** expects a Chromium browser environment with Canvas2D, PixiJS v4, WebAudio, and NW.JS library. A lot of things were patched in order to make it able to run on Hermes VM.

## 1. Load Order

[Compile tool](../tools/js_compile.py) concatenates the modules listed in [the manifest](../src/shim/manifest.json) into a single `bootstrap.js` file compiled as **AOT unit #0**. There are no numeric filename prefixes - the manifest is the single source of truth for load order.

## 2. Patch Registry

Modules do not mutate RPG Maker MV at load time. They register patches, and the registry applies them at the right phase.

Within a phase, patches run in registration order, which is manifest order. Each one runs inside a try-catch block, so a single broken patch is reported instead of killing boot.

| Field | Meaning |
|---|---|
| `id` | Stable name used in logs and conflict reports. |
| `phase` | Patch phase: either `'rpgcore'` (driven by `window.__patchRpgCore()`, after `js/rpg_core.js`) or `'onload'` (driven by `window.__triggerOnload()`, after all 46 plugins). |
| `requires` | Global names that must exist, e.g. `['Game_Map']`. A missing one skips the patch instead of silently doing nothing. |
| `flag` | Feature flag that switches the patch off. |
| `kind` | Patch semantic declaration: either `'transparent'` (identical MV semantics, just faster or smaller) or `'approximation'` (trades exact MV behaviour for Vita performance). |
| `patches` | Targets this patch owns. Two patches claiming the same target means the second silently shadows the first, so the registry warns at boot. |
| `wraps` | Targets this patch deliberately decorates on top of another module (what the profilers do). Never warns. |

## Feature Flags

| Flag | Default | Controls |
|---|---|---|
| `lazyData` | `true` | Split `Troops`/`CommonEvents` loading |
| `mapCache` | `true` | `$dataMap` LRU + lazy event command lists |
| `fastJsonEx` | `true` | Allocation-light `JsonEx` encode/decode |
| `fastInterpreter` | `true` | Cached command-code -> method name dispatch |
| `nativeInterpreter` | `true` | C++ `Game_Interpreter` (`src/native/mv/interpreter.cpp`, all 112 MV commands) |
| `gpuTilemap` | `true` | Hand tile data straight to the GPU renderer |
| `fastPathfinding` | `true` | O(1) spatial hash for A* occupancy |
| `bitmapDedup` | `true` | Avoid `_image` -> `__canvas` duplication |
| `throttleEvents` | `true` | Distance/stagger throttling of event updates |
| `cullSprites` | `true` | Viewport culling + stationary sprite throttle |
| `incrementalRefresh` | `true` | Refresh only switch/variable-dependent events |
| `gpuLighting` | `true` | Native lightmap instead of `TerraxLighting` |
| `pluginDisables` | `true` | Skip heavy PC-only plugin work |
| `lazyCharacterSprites` | `true` | No `Sprite_Character` for events without a graphic |
| `capCommonEvents` | `true` | Shared per-frame command budget instead of 1/16 rate throttling |
| `commonEventBudgetMs` | `2` | Milliseconds per frame shared across parallel common events (`0` disables them) |
| `commonEventBoostMs` | `10` | Raised budget for a window after a real state change |
| `commonEventBoostFrames` | `45` | How long that boost lasts (`0` disables it) |
| `commonEventMessageMs` | `1` | Budget ceiling while a message/choice/number input is on screen (`-1` disables the cap) |
| `uncappedCommonEvents` | `[88]` | Common events exempt from the budget — ids or names, e.g. `[88]` or `['DASH']` |

`frameCap` is the one flag that is not a JS patch: `env.js` forwards it to `__native.setFrameCap()` at load time and the native main loop in [src/native/main.cpp](../src/native/main.cpp) paces to a moving deadline. Without a cap, framerate tracks map complexity (about 48 FPS on an 86-event map against 32 on Map001), so a cap evens out how the game feels between areas. It is the single switch for pacing: it applies to every scene, and the two scaling patches below derive from measured frame delta rather than from the cap value, so they compensate a map that drops below its cap and become no-ops at a steady 60 FPS.

Author-written frame counts stay uncompensated and so run at roughly half speed under a 30 FPS cap - the `Wait` event command, `Game_Screen` fades/tone/shake/zoom and `Game_Picture` moves. That group was already slowed inside `Scene_Map` before the cap went game-wide.

**Pick a cap the heaviest area can actually hold.** The deadline only smooths frames that finish early; once the work exceeds the target the loop just resyncs, so a cap set slightly out of reach is the worst case -- the period then alternates between the target and the overrun, and the movement speed scaler chases it. Measured on Map075 (344 events, ~34 ms of work per frame): a 30 FPS cap gives 28.6-29.5 FPS with 1-3.7 ms of jitter, while a 25 FPS cap gives a flat 25.0 FPS with no jitter at all. `SDL_RENDERER_PRESENTVSYNC` is requested but is not effective on the Vita path (framerates such as 47.7 and 61.0 have been observed, which strict vsync could not produce), so presentation does not quantise the period for us.

`capCommonEvents`, `commonEventBudgetMs` and `uncappedCommonEvents` take effect inside the `gameplay.events` patch, so they also require `throttleEvents` (and therefore `pureMode: false`): turning off event throttling restores stock MV common-event scheduling as well.
| `verifyOccupancy` | `false` | Cross-check the `eventsXyNt` hash against a full scan (slow) |
| `deepEventProfile` | `false` | Per-event timings in `MapProf`/`EvProf` |
| `frameCap` | `30` | Main-loop frame cap in FPS (`0` uses the runtime default of 60) |
| `pureMode` | `false` | Force **every** `'approximation'` patch off at once |
| `profile` | `true` | Run the profilers in `debug.js` |
| `saveHotkey` | `true` | Vita `Select` / desktop `F5` opens `Scene_Save` |

## 3. Module Overview

 - **[registry.js](../src/shim/registry.js):**
   - **Role:** `MV.patch` / `MV.run` / `MV.wrap`, phase execution, feature flags, duplicate-ownership detection.
 - **[core/cache.js](../src/shim/core/cache.js):**
   - **Role:** Centralized JS cache registry (`MV.cache.byteLru`, `countLru`, `register`, `clear`) and unified GC / memory reclaim (`MV.gc.collect`, `onSceneChange`, `onSaveLoad`, `trimImageCache`, `unloadCpu`).
   - **Key Native Bridges (`__native.*`):** `gc`, `memUsageMB`, `memoryConfig`, `canvasStats`, `canvasUnloadCpu`
 - **[core/env.js](../src/shim/core/env.js):**
   - **Role:** Browser globals, timers, input events, `localStorage`, Node `require()`, `XMLHttpRequest`, compiled `Function` cache (`__mvFn`), and the three native entry points (`__patchRpgCore`, `__triggerOnload`, `__tickFrame`).
   - **Key Native Bridges (`__native.*`):** `log`, `error`, `now`, `saveDir`, `gameDir`, `readText`, `writeText`, `fileExists`, `mkdir`, `deleteFile`
 - **[core/canvas.js](../src/shim/core/canvas.js):**
   - **Role:** `HTMLCanvasElement`, `CanvasRenderingContext2D`, `CanvasGradient`, async-backed `Image` with GC finalizer handles, minimal `document`, and the `<script>` loader.
   - **Key Native Bridges (`__native.*`):** `canvasCreate`, `canvasCreateHandle`, `canvasDestroy`, `canvasResize`, `canvasLoadImageAsync`, `canvasLoadImage`, `canvasDrawImage`, `canvasFillRect`, `canvasClearRect`, `canvasFillText`, `canvasGetImageData`, `canvasPutImageData`, `evalScript`, etc.
 - **[core/pixi.js](../src/shim/core/pixi.js):**
   - **Role:** Lightweight native-backed PixiJS v4 replacement (`Container`, `Sprite`, `TilingSprite`, `Graphics`, `Texture`, `BaseTexture`, `RenderTexture`, `Filter` stubs) and recursive scene-graph renderer (`NativeRenderer`).
   - **Key Native Bridges (`__native.*`):** `renderBegin`, `renderEnd`, `renderSpriteBatch`, `renderDraw`, `renderRect`, `renderTilemap`, `renderLightmap`, `tilemapSetFlags`, `canvasDestroy`
 - **[mv/core.js](../src/shim/mv/core.js):**
   - **Role:** Early `rpg_core.js` hooks (`rpgcore` phase): forces the Canvas renderer path, stubs video playback, and replaces `WebAudio` with native `stb_vorbis` / SDL2 audio.
   - **Key Native Bridges (`__native.*`):** `audioLoad`, `audioPlay`, `audioStop`, `audioPos`, `audioUpdate`
 - **[mv/data_save.js](../src/shim/mv/data_save.js):**
   - **Role:** Lazy database and map-script loaders, `$dataMap` LRU, plain-JSON chunked streaming saves, and the fast `JsonEx` encoder/decoder.
   - **Key Native Bridges (`__native.*`):** `readText`, `fileExists`, `saveDir`, `gameDir`, `writeOpen`, `writeChunk`, `writeClose`
 - **[mv/memory.js](../src/shim/mv/memory.js):**
   - **Role:** Deterministic scene teardown (delegating cache trim + GC to `MV.gc`), `ImageCache.limit`, `Bitmap` zero-duplication overrides, GPU-scaled `Window._refreshBack`.
   - **Key Native Bridges (`__native.*`):** `canvasDestroy`, `canvasAdjustTone`, `canvasRotateHue`
 - **[mv/render.js](../src/shim/mv/render.js):**
   - **Role:** GPU `Tilemap` bridge, lazy `Sprite_Picture` / `Sprite_Character` creation, sprite culling/throttling, and native GPU tint.
   - **Key Native Bridges (`__native.*`):** `tilemapSetData`, `tilemapSetFlags`
 - **[mv/timing.js](../src/shim/mv/timing.js):**
   - **Role:** Delta-time movement, animation, and UI speed scaling (`gameplay.speed-scale`, `gameplay.ui-speed-scale`).
   - **Key Native Bridges (`__native.*`):** `now`
 - **[mv/events.js](../src/shim/mv/events.js):**
   - **Role:** Incremental map refresh, native `Game_Interpreter` bridge and state-mirror sync, event classification/throttling, and common-event work budgeting.
   - **Key Native Bridges (`__native.*`):** `now`, `interpRun`, `interpExecSingle`, `interpCompile`, `interpSetOverrides`, `interpReset`, `interpSetSwitch`, `interpSetVar`, `interpSetSelfSwitch`, `interpInvalidateActor`, `interpInvalidateAllActors`
 - **[mv/pathfinding.js](../src/shim/mv/pathfinding.js):**
   - **Role:** Persistent O(1) tile occupancy hash (`Game_Map.eventsXyNt`) and `Game_Event.searchLimit` cap.
 - **[mv/plugins.js](../src/shim/mv/plugins.js):**
   - **Role:** Third-party plugin tweaks and replacements: `TerraxLighting` GPU lightmap + clean `updateMove`, `YEP_EventChasePlayer` short-circuit, and heavy/PC-only disables (`YEP_KeyboardConfig`, `MrTS_DarkRoomCovers`, `VE_FogAndOverlay`, `FilterController`).
   - **Key Native Bridges (`__native.*`):** `renderLightmap`
 - **[debug.js](../src/shim/debug.js):**
   - **Role:** Boot/scene/map profilers and the save-screen shortcut. Loads last so its wrappers sit on top of the patches above.
   - **Key Native Bridges (`__native.*`):** `now`, `memUsageMB`, `canvasStats`

## 4. Detailed Module Breakdown

### [cache.js](../src/shim/core/cache.js)

 - **LRU Primitives (`MV.cache.byteLru`, `MV.cache.countLru`):** Shared byte-budgeted and count-bounded LRU caches with `.get()`, `.put()`, and `.clear()`, used by `mv/data_save.js` (`troops`, `commonEvents`, `maps`, `mapScripts`).
 - **Scoped Cache Registry (`MV.cache.register`, `MV.cache.clear`):** Modules register caches under `'session'` (`fnCache`, `troops`, `commonEvents`, `maps`, `mapScripts`), so returning to `Scene_Title` or loading a save clears all run-scoped caches in one call.
 - **Centralized GC (`MV.gc`):** Single owner of `__native.gc()`, `__native.canvasUnloadCpu()`, `ImageManager._imageCache` LRU trimming, and `__native.memoryConfig()` thresholds, exposed via `MV.gc.onSceneChange(fromName, toName)` and `MV.gc.onSaveLoad()`.

### [env.js](../src/shim/core/env.js)

 - **Window globals:** Sets `window = self = global`, `innerWidth = 816`, `innerHeight = 624`, `devicePixelRatio = 1`, `navigator`, `location`, and stubs (`alert`, `focus`, `close`, `FPSMeter`, `makeVideoPlayableInline`).
 - **Compiled Function Cache (`__mvFn`) & `global.eval` Fast Path:** Memoizes `new Function(paramsKey, body)` calls generated by [patch tool](../tools/js_patch.py) (up to 2,048 entries before clearing) so repeated event scripts and damage formulas are never re-parsed.
 - **Timers & RAF:** Implements `setTimeout`, `clearTimeout`, `setInterval`, `clearInterval`, `requestAnimationFrame`, and `performance.now()` backed by `__native.now()` and drained every frame by `__tickFrame`.
 - **Input Dispatch:** Exposes `__dispatchKey(isDown, keyCode)` and `__dispatchPointer(type, x, y)` called from C++ (`src/native/main.cpp`) to emit standard `keydown`/`keyup`/pointer events.
 - **Persistence:** Minimal Node `require()` supporting `fs` (`existsSync`, `mkdirSync`, `readFileSync`, `writeFileSync`, `unlinkSync`), `path` (`dirname`, `join`), and a no-op `nw.gui` stub.
 - **`XMLHttpRequest`:** Reads packed files asynchronously via `setTimeout(..., 0)` + `__native.readText(url)` (transparently served from `game.pak`).
 - **Native entry points:** `__patchRpgCore()` runs `MV.run('rpgcore')`; `__triggerOnload()` runs `MV.run('onload')` then `window.onload()` and the `load` event; `__tickFrame(nowMs)` drains due timers and the `requestAnimationFrame` queue.

### [canvas.js](../src/shim/core/canvas.js)

 - **`HTMLCanvasElement` & `CanvasRenderingContext2D`:** Wraps a native `Canvas2D` surface (`_id`) and attaches a JSI `HostObject` finalizer handle (`_gcHandle = __native.canvasCreateHandle(id)`) so unreferenced canvases are freed automatically by Hermes GC.
 - **Supported 2D Context API:** State properties (`fillStyle`, `strokeStyle`, `globalAlpha`, `lineWidth`, `font`, `textAlign`, `textBaseline`, `globalCompositeOperation`), `save`/`restore`, `clearRect`, `fillRect`, `strokeRect`, linear/radial `CanvasGradient`, `arc`/`rect`/`fill`, `measureText`/`fillText`/`strokeText`, `drawImage` (3-, 5-, and 9-arg forms), and `getImageData`/`putImageData`.
 - **Async `Image` Loading:** Setting `img.src = url` submits a background decode job via `__native.canvasLoadImageAsync(url)` (2-thread `ImageLoader` pool in C++). Completed jobs invoke `global.__onImageLoaded(reqId, id, w, h)` at the start of the next frame, attaching `_gcHandle` and firing `load` (or `error` if `id == 0`).
 - **`document.createElement(tag)`:** Returns a real `HTMLCanvasElement` for `'canvas'` and a lightweight element stub for all other tags (`script`, `div`, `audio`, `video`, etc.).
 - **Dynamic `<script>` Execution:** `appendChild` intercepts `<script src="...">` elements, updates `document.currentScript` (required by `VE_BasicModule` and plugin discovery), checks `__native.fileExists(src)`, and invokes `__native.evalScript(src)` (which dispatches to the AOT-compiled `SHUnit`).
 - **Script Discovery:** Tracks all appended `<script>` elements so `document.getElementsByTagName('script')` returns the loaded script list.

### [pixi.js](../src/shim/core/pixi.js)

Replaces `pixi.js` v4.5.4 (1.2 MB) with a ~440-line scene graph that renders directly through C++ SDL2/vitaGL:

 - **Core Primitives:** `Point`, `ObservablePoint`, `Rectangle`, `BaseTexture` (with native `canvasDestroy` on `.destroy()`), `Texture`, `RenderTexture`, `Container`, `Sprite`, `TilingSprite`, `Graphics`, `Filter` / `ColorMatrixFilter` stubs, and `PIXI.tilemap` container stubs.
 - **`NativeRenderer.prototype.render(stage)`:**
   - Calls `stage.updateTransform()`.
   - Calls `__native.renderBegin()`.
   - Recursively walks the scene tree (`_renderNode`), skipping invisible nodes, closed `Window`s (`openness <= 0`), zero-scale or zero-alpha subtrees, and off-screen sprites (viewport-culled against `[-64..880, -64..688]`).
   - Dispatches GPU `Tilemap` layers (`_gpuTileLayer`) to `__native.renderTilemap`, GPU `TerraxLighting` layers (`_gpuLightmask`) to `_renderGpuLights()` → `__native.renderLightmap`, `PIXI.Graphics` fills (e.g. screen fade) to `__native.renderRect`, and packs `Sprite`/`TilingSprite`/`_blendColor` draws into a reusable `Float32Array` (512 sprites × 15 floats) flushed via `__native.renderSpriteBatch` (`src/native/mv/sprite_renderer.cpp`) before any non-sprite draw or `renderEnd` (falling back to `__native.renderDraw` if unavailable).
   - Calls `__native.renderEnd()` and logs a 60-frame `RenProf` breakdown (`xform`, `begin`, `walk+draw`, `present`, `draws/f`).

### [mv_core.js](../src/shim/mv/core.js)

`mv.rpg-core` runs in the `rpgcore` phase, immediately after `rpg_core.js` executes:

- **`Graphics` Overrides:** Forces Canvas renderer mode (`isWebGL = false`, `_createRenderer` creates `PIXI.CanvasRenderer`), marks fonts immediately loaded (`isFontLoaded = true`), logs `Graphics.printError` to `debug.log`, and stubs `playVideo`/`isVideoPlaying` (skips `movies/intro.webm`).
- **`WebAudio` Replacement:** Routes `WebAudio` instances directly to C++ `AudioEngine` via `__native.audioLoad`, `audioPlay`, `audioStop`, `audioPos`, `audioIsPlaying`, and `audioUpdate` (with live `volume`, `pitch`, and `pan` setters). If `__native.audioPlay` returns `false` (e.g., a rarely-used static SE like Save was evicted from `AudioEngine`'s 24-slot mixer table), `WebAudio.prototype.play` transparently reloads `this._url` and replays it.

`mv.graphics-late` then re-applies `isFontLoaded` and guards `Graphics._clearUpperCanvas` in the `onload` phase.

### [data_save.js](../src/shim/mv/data_save.js)

 - **`DataManager.loadDataFile`:** Intercepts `Troops.json` (served via ES6 `Proxy` from `data/troops/<id>.json`, LRU cap 8) and `CommonEvents.json` (lazy `.list` getters from `data/common_events/<id>.json`, LRU cap 128).
 - **`DataManager.loadMapData`:** Caches the last 4 parsed `$dataMap` objects and attaches lazy `.list` getters for split `data/map_scripts/<MapXXX>/<eventId>.json` event command lists (LRU cap 96).
 - **`DataManager.loadGlobalInfo` & `StorageManager`:** Caches `global.rpgsave` in memory and writes plain UTF-8 JSON saves (instead of `LZString.compressToBase64()`, which exhausts Hermes's HiddenClass/SymbolID table), while transparently decompressing legacy LZString saves on read.
 - **Chunked Streaming Saves (`DataManager.saveGameWithoutRescue` / `JsonEx.stringifyToFile`):** On Vita, saves exceeding ~1.03 MB cause Hermes's `JSONStringifyer` `SmallVector<char16_t>` to double from 2.06 MB to 4.12 MB via `realloc()`, aborting with `LLVM ERROR: out of memory` when `Newlib heap` is fragmented and `ScePhyMemPartGame` has <4 MB free. `JsonEx.stringifyToFile` encodes via `JsonEx._encode`, walks the graph recursively, and flushes 32 KB chunks directly to disk through `__native.writeOpen` / `writeChunk` / `writeClose` (calling `JSON.stringify` only on individual keys/strings), always closing the handle and restoring circular refs/metadata in `finally` so `DataManager.saveGame`'s backup-rescue path stays intact.
 - **Fast `JsonEx`:** Replaces `_encode` / `_decode` / `_cleanMetadata` with allocation-light versions (100% compatible with the MV `.rpgsave` format) that avoid `RegExp`, `Object.keys().forEach()`, and primitive recursion across 3,500+ switches and variables.

### [memory.js](../src/shim/mv/memory.js)

 - **`SceneManager.changeScene`:** Deterministically destroys outgoing `Window` mutable bitmaps (`_windowBackSprite`, `_windowFrameSprite`, `_contents`), unloads unused file-backed CPU pixel buffers via `__native.canvasUnloadCpu()`, trims `ImageCache` LRU (keeping `img/system/` and the 8 most recent tilesets), and runs smart conditional `__native.gc()` (skipped on `Scene_Boot` and lightweight UI/map transitions unless entering `Scene_Battle` or memory exceeds `36 MB` JS / `28–36 MB` Canvases).
 - **GPU `Window._refreshBack`:** Replaces software tiling of `Window.png` backgrounds with a GPU-scaled `Sprite` referencing `this._windowskin` (`0,0,96,96`), eliminating ~10–15 MB of mutable Canvas2D RAM in battle and speeding up menu/battle creation by `10×`.
 - **`ImageCache.limit`:** Capped at `6 MPix`.
 - **`Bitmap` Zero-Duplication Overrides:**
   - `width` / `height` getters avoid forcing `_createCanvas()` on deferred bitmaps.
   - `blt` and `bltImage` draw directly from `source.__canvas || source._image` instead of triggering `source._canvas`.
   - `adjustTone` executes in-place in C++ via `__native.canvasAdjustTone`.
   - `rotateHue` executes in-place in C++ via `__native.canvasRotateHue` (skipping transparent and grayscale pixels, eliminating the ~1 s JS `getImageData`/`putImageData` freeze on hue-rotated battle animations such as Elite Guard's `Morning star` and `Hack`).
   - `_createCanvas` destroys `this._image` immediately after copying (only when `this._image._id` is non-zero) and updates `this.__baseTexture` in place so existing `Sprite` references stay valid.
   - `blur` is stubbed to a no-op (skips expensive 816×624 software Gaussian blur on menu snapshots).

### [render.js](../src/shim/mv/render.js)

 - **Direct GPU Tile Maps:** Overrides `Tilemap._createLayers`, `setData`, `updateTransform`, `_paintAllTiles`, and `_updateLayerPositions` to hand map data and tile flags directly to `src/native/mv/tilemap_renderer.cpp`. Throttles `Tilemap._sortChildren` to every 8th frame.
 - **Native GPU Lighting:** Replaces `Spriteset_Map.prototype.createLightmask` with a lightweight `_gpuLightmask` container that scans map event notes (`light`, `fire`, `flashlight`, `daynight`) once per map and feeds active player/torch lights (with flicker, light IDs, and kill switches) to `__native.renderLightmap()` (`< 1 ms/frame`).
 - **Lazy Pictures:** Lazy `Sprite_Picture` creation on-demand in `Spriteset_Base` (using `global.Graphics`, not shadowed `PIXI.Graphics` from `pixi.js`) + empty-picture fast-path.
 - **Lazy Character Sprites** (`lazyCharacterSprites`)**:** About half the events on a dense map are triggers or light markers with no graphic on any page (161 of 328 on Map001), yet MV builds a `Sprite_Character` for each, costing an `update()` call and a scene-graph node every frame. Those sprites are skipped and created on demand if the event is ever given a graphic (`setImage`/`setTileImage`) or requests a balloon or animation. Skipped ids are tracked in a closure map, so the hooks are O(1) and nothing is written onto `Game_Event`.
 - **Sprite Culling:** Viewport culling, invisible-event fast-skip, inline `screenX`/`screenY` on non-looping maps, and 30/15 Hz stationary throttling for `Sprite_Character`.
 - **Native Tint:** `Sprite._needsTint` returns `false` so blend/colour tone goes through the GPU instead of software `_tinter` canvases.

### [gameplay.js](../src/shim/mv/events.js)

 - **Native Game Interpreter (`nativeInterpreter`):** Replaces `Game_Interpreter.prototype.update`, `executeCommand`, and the budgeted common-event loop (`_ceRun`) with the C++ `mv::GameInterpreter` in [src/native/mv/interpreter.cpp](../src/native/mv/interpreter.cpp) (`__native.interpRun` / `interpExecSingle`), covering all 112 RPG Maker MV event commands (`101`–`603`). Lists with `>= 16` commands are compiled on their 2nd run (`__native.interpCompile`) into a non-enumerable `_mvLid` handle (invisible to `JsonEx` saves) with O(1) branch, loop, and label jump tables. Wraps switch, variable, self-switch, actor/party, and save-load mutations to keep the native mirrors synced (actor state invalidation is gated on `this.isActor()` so enemies pay zero overhead), registers plugin-overridden commands (`101`, `126`–`128`, `201`, `203`) via `__native.interpSetOverrides`, and exposes `_mvEvalExpr`/`_mvEvalScript` (using `__mvFn`) for `111`/`122`/`355` scripts.
 - **Incremental Map Refresh:** Skips no-op `Game_Switches` / `Game_Variables` writes and tracks switch/variable -> event dependency maps in closure variables (never serialized into saves) so only affected events refresh.
 - **Event Update Pipeline:** Caches the filtered `Game_Map.events()` list by array identity, keeps an O(1) "any event starting" counter in sync via `Game_Event.start` / `clearStartingFlag`, and applies distance-based and staggered throttling in `Game_Map.updateEvents` (full rate for moving/chasing/autorun events and parallel `DASH` common event #88).
 - **Event Classification:** `updateEvents` used to re-derive each event's category from ~12 properties every frame, so frame time scaled with map size rather than with work done (24 of Map001's 328 events update per frame, but all 328 were inspected). The static half of that decision is cached per event id in closure-side arrays — never on the `Game_Event` objects, which are serialized into saves — and re-derived on `Game_Event.refresh` / `setStepAnime`. Events that become busy at runtime (forced move route, jump, step, balloon, animation) are promoted to full rate by hooks on those methods and demoted once settled, and every 64th frame re-derives everything as a safety net. Update rates are unchanged: an event updates on exactly the same frames as before.
 - **Common Event Work Capping** (`capCommonEvents`)**:** `Game_Interpreter.update()` runs `while (isRunning())` and only stops at a wait, a scene change, or `checkFreeze()`'s 100,000-command ceiling. Fear & Hunger's parallel common events contain no waits, so a single update executes the whole list and then restarts it: `CE#41` is 2,130 commands (~28 ms) and the outfit-change family (`CE#39/41/42/43/44/50/65`, all gated on switch 79) is ~12,000 commands that are live simultaneously. Rate-throttling them to 1/16 kept the average tolerable but turned the cost into a ~28 ms hitch every 16 frames. Instead every common event is visited every frame and stops once a shared budget of `commonEventBudgetMs` milliseconds is spent; a cut-off interpreter stays running and resumes exactly where it left off next frame, giving a flat frame cost.
 - **Message-Time Budget Cap** (`commonEventMessageMs`)**:** While `$gameMessage.isBusy()` the player cannot move but `Window_Message` rasterizes glyphs every frame, which showed up as a framerate drop while text printed. The budget is capped during messages, choices and number input — mainly to suppress the *boost*, which dialogue's own switch writes keep retriggering (`ceBoost` is routinely 70%+ there). Safe to starve: the uncapped list has already run, and a cut-off interpreter resumes at the same command. Reported as `ceMsg=NN%`.
 - **Chase Short-Circuit:** Short-circuited `YEP_EventChasePlayer` (`updateSelfMovement`/`updateAlert`) on inert fixed events.
 - **O(1) Event Occupancy:** Vanilla `eventsXyNt()` filters every map event per call, and `canPass()` calls it for each move attempt — the player's own movement, every self-moving event, and ~2,000 times per A* search. A persistent tile -> events hash replaces the scan, kept exact by updating the two affected buckets whenever an event changes tile or through-ness (`setPosition`, `copyPosition`, `locate`, `moveStraight`, `moveDiagonally`, `jump`, `setThrough`) and dropped on `setupEvents`. Previously the hash was a snapshot rebuilt inside `findDirectionTo`, which left every other caller on the O(N) path.
 - **Guard Pathfinding Fix:** Caps `Game_Event.prototype.searchLimit` to `8` and adds a short `_stopCount` cooldown when a chasing guard is blocked.
 - **Clean `updateMove`:** Restores `Game_CharacterBase.prototype.updateMove` without `TerraxLighting.js`'s per-frame `note.split(" ")` (the native lightmap reads `_realX`/`_realY` directly).
 - **Realtime Movement Scaling:** `SceneManager.updateMain` tracks smoothed delta time (`_vitaSpeedScale`, clamped `1.0–2.2×`) and scales `Game_CharacterBase.distancePerFrame`, `animationWait`, and `Scene_Base.fadeSpeed`.
 - **Realtime UI & Animation Scaling:** MV times window open/close, message typing, cursor blink, balloons, scrolling text, animations, damage popups, battle log waits, battler movement, actor motion poses, state overlays and enemy effects in *frames*, which the frame cap stretched. `_vitaSpeedScale` scales each by one of three means: the step (`openness`, countdowns), the threshold (`Sprite_Animation._rate`, `motionSpeed`, `animationWait`, `startMove` duration) where the caller compares against it with `%` or `>=` and so needs it integral, or extra ticks per frame (`Window_Message.updateMessage`, `Sprite_Enemy.updateEffect`) where the handler bakes the duration into its own arithmetic. `Game_Screen`/`Game_Picture` durations and `Wait` stay unscaled — they are author-timed and interlock with fixed waits.
 - **Heavy Plugin Disables:** Skips `YEP_KeyboardConfig` boot-time scan (`DataManager.processKeyConfigCommentTags`), disables `MrTS_DarkRoomCovers`, `VE_FogAndOverlay`, and `FilterController.updateTKMfilters` while keeping plugin commands/variables intact.

### [debug.js](../src/shim/debug.js)

 - **Diagnostics:** Logs 60-frame `Perf` (with `[WAITING: ...]` image load diagnostics), `[BootProf]`, `[SceneProf]`, `SMProf`, `MapProf`/`EvProf`, and `SceneManager.goto` heap/canvas stats.
 - **Shortcut:** Binds Vita `Select` / desktop `F5` (`keyCode 116`) to open `Scene_Save`.
 - **Note:** The per-phase timers inside `SceneManager.changeScene` (`memory.js`) and `SceneManager.updateMain` (`gameplay.js`) stay inline in those functions, because a wrapper cannot measure phases inside a replaced function. Both read `MV.flags.profile` once at patch time, so `profile: false` skips their `__native.now()` calls and logging entirely.

## 5. Tried and Failed

Approaches that were implemented, measured on device, and reverted. Recorded so they are not retried blind.

### V-Blank Frame Pacing

#### Idea

`SDL_RENDERER_PRESENTVSYNC` is requested but is not effective on the Vita path, so nothing quantises the frame period and the software deadline in [src/native/main.cpp](../src/native/main.cpp) free-runs against a `steady_clock`. 

The thought was that pacing on the display's vblank counter (`sceDisplayGetVcount` / `sceDisplayWaitVblankStart`) would force the period onto whole 16.67 ms steps regardless, so an overrunning frame would cost exactly one extra vblank and the next frame would re-lock instead of the period smearing to an arbitrary value for the speed scaler to chase.

#### Result

Measurably worse. 

The deadline can never release a frame early, so all of its error is overrun. The vblank pacer produced 25 early frames against 24 late ones — a near-symmetric ±1 vblank spread, the signature of a race between `sceDisplayWaitVblankStart()` returning and `sceDisplayGetVcount()` incrementing. 

That added jitter rather than removing it. Retrying this would need a vblank primitive whose phase relationship to the counter is known, not a tweak to the wait loop.

#### Changes Made

The frame-period histogram the experiment was built to evaluate, which is now permanent on the heartbeat line.