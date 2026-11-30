# Shim Reference (Fear & Hunger Vita)

**Fear & Hunger** expects a Chromium browser environment with Canvas2D, PixiJS v4, WebAudio, and NW.JS library. A lot of things were patched in order to make it able to run on Hermes VM.

## Load Order

[Compile tool](../tools/js_compile.py) concatenates the modules listed in [the manifest](../src/shim/manifest.json) into a single `bootstrap.js` file compiled as **AOT unit #0**. There are no numeric filename prefixes - the manifest is the single source of truth for load order.

## Patch Registry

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
| `gpuTilemap` | `true` | Hand tile data straight to the GPU renderer |
| `fastPathfinding` | `true` | O(1) spatial hash for A* occupancy |
| `bitmapDedup` | `true` | Avoid `_image` -> `__canvas` duplication |
| `throttleEvents` | `true` | Distance/stagger throttling of event updates |
| `cullSprites` | `true` | Viewport culling + stationary sprite throttle |
| `incrementalRefresh` | `true` | Refresh only switch/variable-dependent events |
| `speedScale` | `true` | Scale movement by real frame delta |
| `gpuLighting` | `true` | Native lightmap instead of `TerraxLighting` |
| `pluginDisables` | `true` | Skip heavy PC-only plugin work |
| `lazyCharacterSprites` | `true` | No `Sprite_Character` for events without a graphic |
| `capCommonEvents` | `true` | Shared per-frame command budget instead of 1/16 rate throttling |
| `commonEventBudgetMs` | `2` | Milliseconds per frame shared across parallel common events (`0` disables them) |
| `commonEventBoostMs` | `10` | Raised budget for a window after a real state change |
| `commonEventBoostFrames` | `45` | How long that boost lasts (`0` disables it) |
| `frameCapScenes` | `['Scene_Map']` | Scenes the frame cap applies to, by constructor name |
| `uncappedCommonEvents` | `[88]` | Common events exempt from the budget — ids or names, e.g. `[88]` or `['DASH']` |

`frameCap` is the one flag that is not a JS patch: `env.js` forwards it to `__native.setFrameCap()` at load time and the native main loop in [src/main.cpp](../src/main.cpp) paces to a moving deadline. Without a cap, framerate tracks map complexity (about 48 FPS on an 86-event map against 32 on Map001), so a cap evens out how the game feels between areas. Walking speed is unaffected because `Game_CharacterBase.distancePerFrame` is already scaled by real frame delta (`speedScale`).

**Pick a cap the heaviest area can actually hold.** The deadline only smooths frames that finish early; once the work exceeds the target the loop just resyncs, so a cap set slightly out of reach is the worst case -- the period then alternates between the target and the overrun, and the movement speed scaler chases it. Measured on Map075 (344 events, ~34 ms of work per frame): a 30 FPS cap gives 28.6-29.5 FPS with 1-3.7 ms of jitter, while a 25 FPS cap gives a flat 25.0 FPS with no jitter at all. `SDL_RENDERER_PRESENTVSYNC` is requested but is not effective on the Vita path (framerates such as 47.7 and 61.0 have been observed, which strict vsync could not produce), so presentation does not quantise the period for us.

`capCommonEvents`, `commonEventBudgetMs` and `uncappedCommonEvents` take effect inside the `gameplay.events` patch, so they also require `throttleEvents` (and therefore `pureMode: false`): turning off event throttling restores stock MV common-event scheduling as well.
| `verifyOccupancy` | `false` | Cross-check the `eventsXyNt` hash against a full scan (slow) |
| `deepEventProfile` | `false` | Per-event timings in `MapProf`/`EvProf` |
| `frameCap` | `30` | Main-loop frame cap in FPS (`0` uses the runtime default of 60) |
| `pureMode` | `false` | Force **every** `'approximation'` patch off at once |
| `profile` | `true` | Run the profilers in `debug.js` |
| `saveHotkey` | `true` | Vita `Select` / desktop `F5` opens `Scene_Save` |

## Module Overview

 - **[registry.js](../src/shim/registry.js):**
   - **Role:** `FH.patch` / `FH.run` / `FH.wrap`, phase execution, feature flags, duplicate-ownership detection.
 - **[env.js](../src/shim/env.js):**
   - **Role:** Browser globals, timers, input events, `localStorage`, Node `require()`, `XMLHttpRequest`, compiled `Function` cache (`__fhFn`), and the three native entry points (`__patchRpgCore`, `__triggerOnload`, `__tickFrame`).
   - **Key Native Bridges (`__native.*`):** `log`, `error`, `now`, `saveDir`, `gameDir`, `readText`, `writeText`, `fileExists`, `mkdir`, `deleteFile`
 - **[canvas.js](../src/shim/canvas.js):**
   - **Role:** `HTMLCanvasElement`, `CanvasRenderingContext2D`, `CanvasGradient`, async-backed `Image` with GC finalizer handles, minimal `document`, and the `<script>` loader.
   - **Key Native Bridges (`__native.*`):** `canvasCreate`, `canvasCreateHandle`, `canvasDestroy`, `canvasResize`, `canvasLoadImageAsync`, `canvasLoadImage`, `canvasDrawImage`, `canvasFillRect`, `canvasClearRect`, `canvasFillText`, `canvasGetImageData`, `canvasPutImageData`, `evalScript`, etc.
 - **[pixi.js](../src/shim/pixi.js):**
   - **Role:** Lightweight native-backed PixiJS v4 replacement (`Container`, `Sprite`, `TilingSprite`, `Graphics`, `Texture`, `BaseTexture`, `RenderTexture`, `Filter` stubs) and recursive scene-graph renderer (`NativeRenderer`).
   - **Key Native Bridges (`__native.*`):** `renderBegin`, `renderEnd`, `renderDraw`, `renderRect`, `renderTilemap`, `renderLightmap`, `tilemapSetFlags`, `canvasDestroy`
 - **[mv_core.js](../src/shim/mv_core.js):**
   - **Role:** Early `rpg_core.js` hooks (`rpgcore` phase): forces the Canvas renderer path, stubs video playback, and replaces `WebAudio` with native `stb_vorbis` / SDL2 audio.
   - **Key Native Bridges (`__native.*`):** `audioLoad`, `audioPlay`, `audioStop`, `audioPos`, `audioUpdate`
 - **[data_save.js](../src/shim/data_save.js):**
   - **Role:** Lazy database and map-script loaders, `$dataMap` LRU, plain-JSON saves, and the fast `JsonEx` encoder/decoder.
   - **Key Native Bridges (`__native.*`):** `readText`, `fileExists`, `saveDir`, `gameDir`
 - **[memory.js](../src/shim/memory.js):**
   - **Role:** Deterministic scene teardown + smart GC, `ImageCache` LRU trim, `Bitmap` zero-duplication overrides, GPU-scaled `Window._refreshBack`.
   - **Key Native Bridges (`__native.*`):** `gc`, `memUsageMB`, `canvasStats`, `canvasDestroy`, `canvasAdjustTone`
 - **[render.js](../src/shim/render.js):**
   - **Role:** GPU `Tilemap` and `TerraxLighting` bridges, lazy `Sprite_Picture` creation, sprite culling and throttling.
   - **Key Native Bridges (`__native.*`):** `tilemapSetData`, `tilemapSetFlags`, `renderLightmap`
 - **[gameplay.js](../src/shim/gameplay.js):**
   - **Role:** Incremental map refresh, event update throttling, A* guard-chase spatial hash, realtime movement scaling, heavy plugin disables.
   - **Key Native Bridges (`__native.*`):** `now`
 - **[debug.js](../src/shim/debug.js):**
   - **Role:** Boot/scene/map profilers and the save-screen shortcut. Loads last so its wrappers sit on top of the patches above.
   - **Key Native Bridges (`__native.*`):** `now`, `memUsageMB`, `canvasStats`

## Detailed Module Breakdown

### [env.js](../src/shim/env.js)

 - **Window globals:** Sets `window = self = global`, `innerWidth = 816`, `innerHeight = 624`, `devicePixelRatio = 1`, `navigator`, `location`, and stubs (`alert`, `focus`, `close`, `FPSMeter`, `makeVideoPlayableInline`).
 - **Compiled Function Cache (`__fhFn`) & `global.eval` Fast Path:** Memoizes `new Function(paramsKey, body)` calls generated by [patch tool](../tools/js_patch.py) (up to 2,048 entries before clearing) so repeated event scripts and damage formulas are never re-parsed.
 - **Timers & RAF:** Implements `setTimeout`, `clearTimeout`, `setInterval`, `clearInterval`, `requestAnimationFrame`, and `performance.now()` backed by `__native.now()` and drained every frame by `__tickFrame`.
 - **Input Dispatch:** Exposes `__dispatchKey(isDown, keyCode)` and `__dispatchPointer(type, x, y)` called from C++ (`src/main.cpp`) to emit standard `keydown`/`keyup`/pointer events.
 - **Persistence:** Minimal Node `require()` supporting `fs` (`existsSync`, `mkdirSync`, `readFileSync`, `writeFileSync`, `unlinkSync`), `path` (`dirname`, `join`), and a no-op `nw.gui` stub.
 - **`XMLHttpRequest`:** Reads packed files asynchronously via `setTimeout(..., 0)` + `__native.readText(url)` (transparently served from `game.pak`).
 - **Native entry points:** `__patchRpgCore()` runs `FH.run('rpgcore')`; `__triggerOnload()` runs `FH.run('onload')` then `window.onload()` and the `load` event; `__tickFrame(nowMs)` drains due timers and the `requestAnimationFrame` queue.

### [canvas.js](../src/shim/canvas.js)

 - **`HTMLCanvasElement` & `CanvasRenderingContext2D`:** Wraps a native `Canvas2D` surface (`_id`) and attaches a JSI `HostObject` finalizer handle (`_gcHandle = __native.canvasCreateHandle(id)`) so unreferenced canvases are freed automatically by Hermes GC.
 - **Supported 2D Context API:** State properties (`fillStyle`, `strokeStyle`, `globalAlpha`, `lineWidth`, `font`, `textAlign`, `textBaseline`, `globalCompositeOperation`), `save`/`restore`, `clearRect`, `fillRect`, `strokeRect`, linear/radial `CanvasGradient`, `arc`/`rect`/`fill`, `measureText`/`fillText`/`strokeText`, `drawImage` (3-, 5-, and 9-arg forms), and `getImageData`/`putImageData`.
 - **Async `Image` Loading:** Setting `img.src = url` submits a background decode job via `__native.canvasLoadImageAsync(url)` (2-thread `ImageLoader` pool in C++). Completed jobs invoke `global.__onImageLoaded(reqId, id, w, h)` at the start of the next frame, attaching `_gcHandle` and firing `load` (or `error` if `id == 0`).
 - **`document.createElement(tag)`:** Returns a real `HTMLCanvasElement` for `'canvas'` and a lightweight element stub for all other tags (`script`, `div`, `audio`, `video`, etc.).
 - **Dynamic `<script>` Execution:** `appendChild` intercepts `<script src="...">` elements, updates `document.currentScript` (required by `VE_BasicModule` and plugin discovery), checks `__native.fileExists(src)`, and invokes `__native.evalScript(src)` (which dispatches to the AOT-compiled `SHUnit`).
 - **Script Discovery:** Tracks all appended `<script>` elements so `document.getElementsByTagName('script')` returns the loaded script list.

### [pixi.js](../src/shim/pixi.js)

Replaces `pixi.js` v4.5.4 (1.2 MB) with a ~440-line scene graph that renders directly through C++ SDL2/vitaGL:

 - **Core Primitives:** `Point`, `ObservablePoint`, `Rectangle`, `BaseTexture` (with native `canvasDestroy` on `.destroy()`), `Texture`, `RenderTexture`, `Container`, `Sprite`, `TilingSprite`, `Graphics`, `Filter` / `ColorMatrixFilter` stubs, and `PIXI.tilemap` container stubs.
 - **`NativeRenderer.prototype.render(stage)`:**
   - Calls `stage.updateTransform()`.
   - Calls `__native.renderBegin()`.
   - Recursively walks the scene tree (`_renderNode`), skipping invisible nodes, closed `Window`s (`openness <= 0`), zero-scale or zero-alpha subtrees, and off-screen sprites (viewport-culled against `[-64..880, -64..688]`).
   - Dispatches GPU `Tilemap` layers (`_gpuTileLayer`) to `__native.renderTilemap`, GPU `TerraxLighting` layers (`_gpuLightmask`) to `_renderGpuLights()` → `__native.renderLightmap`, `PIXI.Graphics` fills (e.g. screen fade) to `__native.renderRect`, and `Sprite`/`TilingSprite` draws to `__native.renderDraw`.
   - Calls `__native.renderEnd()` and logs a 60-frame `RenProf` breakdown (`xform`, `begin`, `walk+draw`, `present`, `draws/f`).

### [mv_core.js](../src/shim/mv_core.js)

`mv.rpg-core` runs in the `rpgcore` phase, immediately after `rpg_core.js` executes:

- **`Graphics` Overrides:** Forces Canvas renderer mode (`isWebGL = false`, `_createRenderer` creates `PIXI.CanvasRenderer`), marks fonts immediately loaded (`isFontLoaded = true`), logs `Graphics.printError` to `debug.log`, and stubs `playVideo`/`isVideoPlaying` (skips `movies/intro.webm`).
- **`WebAudio` Replacement:** Routes `WebAudio` instances directly to C++ `AudioEngine` via `__native.audioLoad`, `audioPlay`, `audioStop`, `audioPos`, and `audioUpdate` (with live `volume`, `pitch`, and `pan` setters).

`mv.graphics-late` then re-applies `isFontLoaded` and guards `Graphics._clearUpperCanvas` in the `onload` phase.

### [data_save.js](../src/shim/data_save.js)

 - **`DataManager.loadDataFile`:** Intercepts `Troops.json` (served via ES6 `Proxy` from `data/troops/<id>.json`, LRU cap 8) and `CommonEvents.json` (lazy `.list` getters from `data/common_events/<id>.json`, LRU cap 128).
 - **`DataManager.loadMapData`:** Caches the last 4 parsed `$dataMap` objects and attaches lazy `.list` getters for split `data/map_scripts/<MapXXX>/<eventId>.json` event command lists (LRU cap 96).
 - **`DataManager.loadGlobalInfo` & `StorageManager`:** Caches `global.rpgsave` in memory and writes plain UTF-8 JSON saves (instead of `LZString.compressToBase64()`, which exhausts Hermes's HiddenClass/SymbolID table), while transparently decompressing legacy LZString saves on read.
 - **Fast `JsonEx`:** Replaces `_encode` / `_decode` / `_cleanMetadata` with allocation-light versions (100% compatible with the MV `.rpgsave` format) that avoid `RegExp`, `Object.keys().forEach()`, and primitive recursion across 3,500+ switches and variables.

### [memory.js](../src/shim/memory.js)

 - **`SceneManager.changeScene`:** Deterministically destroys outgoing `Window` mutable bitmaps (`_windowBackSprite`, `_windowFrameSprite`, `_contents`), trims `ImageCache` LRU (keeping `img/system/` and the 8 most recent tilesets), and runs smart conditional `__native.gc()` (skipped on `Scene_Boot` and lightweight UI/map transitions unless entering `Scene_Battle` or memory exceeds `28 MB` JS / `44–52 MB` Canvases).
 - **GPU `Window._refreshBack`:** Replaces software tiling of `Window.png` backgrounds with a GPU-scaled `Sprite` referencing `this._windowskin` (`0,0,96,96`), eliminating ~10–15 MB of mutable Canvas2D RAM in battle and speeding up menu/battle creation by `10×`.
 - **`ImageCache.limit`:** Capped at `6 MPix`.
 - **`Bitmap` Zero-Duplication Overrides:**
   - `width` / `height` getters avoid forcing `_createCanvas()` on deferred bitmaps.
   - `blt` and `bltImage` draw directly from `source.__canvas || source._image` instead of triggering `source._canvas`.
   - `adjustTone` executes in-place in C++ via `__native.canvasAdjustTone`.
   - `_createCanvas` destroys `this._image` immediately after copying (only when `this._image._id` is non-zero) and updates `this.__baseTexture` in place so existing `Sprite` references stay valid.
   - `blur` is stubbed to a no-op (skips expensive 816×624 software Gaussian blur on menu snapshots).

### [render.js](../src/shim/render.js)

 - **Direct GPU Tile Maps:** Overrides `Tilemap._createLayers`, `setData`, `updateTransform`, `_paintAllTiles`, and `_updateLayerPositions` to hand map data and tile flags directly to `src/tilemap_renderer.cpp`. Throttles `Tilemap._sortChildren` to every 8th frame.
 - **Native GPU Lighting:** Replaces `Spriteset_Map.prototype.createLightmask` with a lightweight `_gpuLightmask` container that scans map event notes (`light`, `fire`, `flashlight`, `daynight`) once per map and feeds active player/torch lights (with flicker, light IDs, and kill switches) to `__native.renderLightmap()` (`< 1 ms/frame`).
 - **Lazy Pictures:** Lazy `Sprite_Picture` creation on-demand in `Spriteset_Base` (using `global.Graphics`, not shadowed `PIXI.Graphics` from `pixi.js`) + empty-picture fast-path.
 - **Lazy Character Sprites** (`lazyCharacterSprites`)**:** About half the events on a dense map are triggers or light markers with no graphic on any page (161 of 328 on Map001), yet MV builds a `Sprite_Character` for each, costing an `update()` call and a scene-graph node every frame. Those sprites are skipped and created on demand if the event is ever given a graphic (`setImage`/`setTileImage`) or requests a balloon or animation. Skipped ids are tracked in a closure map, so the hooks are O(1) and nothing is written onto `Game_Event`.
 - **Sprite Culling:** Viewport culling, invisible-event fast-skip, inline `screenX`/`screenY` on non-looping maps, and 30/15 Hz stationary throttling for `Sprite_Character`.
 - **Native Tint:** `Sprite._needsTint` returns `false` so blend/colour tone goes through the GPU instead of software `_tinter` canvases.

### [gameplay.js](../src/shim/gameplay.js)

 - **Incremental Map Refresh:** Skips no-op `Game_Switches` / `Game_Variables` writes and tracks switch/variable -> event dependency maps in closure variables (never serialized into saves) so only affected events refresh.
 - **Event Update Pipeline:** Caches the filtered `Game_Map.events()` list by array identity, keeps an O(1) "any event starting" counter in sync via `Game_Event.start` / `clearStartingFlag`, and applies distance-based and staggered throttling in `Game_Map.updateEvents` (full rate for moving/chasing/autorun events and parallel `DASH` common event #88).
 - **Event Classification:** `updateEvents` used to re-derive each event's category from ~12 properties every frame, so frame time scaled with map size rather than with work done (24 of Map001's 328 events update per frame, but all 328 were inspected). The static half of that decision is cached per event id in closure-side arrays — never on the `Game_Event` objects, which are serialized into saves — and re-derived on `Game_Event.refresh` / `setStepAnime`. Events that become busy at runtime (forced move route, jump, step, balloon, animation) are promoted to full rate by hooks on those methods and demoted once settled, and every 64th frame re-derives everything as a safety net. Update rates are unchanged: an event updates on exactly the same frames as before.
 - **Common Event Work Capping** (`capCommonEvents`)**:** `Game_Interpreter.update()` runs `while (isRunning())` and only stops at a wait, a scene change, or `checkFreeze()`'s 100,000-command ceiling. Fear & Hunger's parallel common events contain no waits, so a single update executes the whole list and then restarts it: `CE#41` is 2,130 commands (~28 ms) and the outfit-change family (`CE#39/41/42/43/44/50/65`, all gated on switch 79) is ~12,000 commands that are live simultaneously. Rate-throttling them to 1/16 kept the average tolerable but turned the cost into a ~28 ms hitch every 16 frames. Instead every common event is visited every frame and stops once a shared budget of `commonEventBudgetMs` milliseconds is spent; a cut-off interpreter stays running and resumes exactly where it left off next frame, giving a flat frame cost.

   The budget is deliberately measured in **time, not commands**. `command111` skips untaken branches by advancing `_index` without going through `executeCommand()`, so these 1,100-2,300 command lists only *execute* about 200 commands per pass, and per-command cost ranges from ~13 us (`CE#41`) to ~180 us (`CE#73`) depending on the mix of scripts and image changes. A first attempt used a 192-command budget, which turned out to be roughly one full pass of a big common event per frame -- about 16x the throughput of the 1/16 rate it replaced -- and tripled `events+ce` while also making `refreshIfNeeded` fire every frame. `__native.now()` is a JSI host call, so it is checked once every 4 commands; overshoot is bounded by 4 commands. Only one interpreter is ever left suspended: a cut-off `Game_Interpreter` keeps its command list reachable, and the lazy loader can only free a list nothing references, so round-robin across partial passes pinned up to 69 of these arrays at once and ended in a native `std::bad_alloc`. One pass is finished before the next starts.

The outfit-change common events are **pollers** -- `CE#41` alone tests 63 switches and 30 actor states before calling `setCharacterImage`/`setFaceImage`/`setBattlerImage`, and the limb-loss flags are switches (`mercenary_leg1`, `guard1_R_leg`). At the idle budget their poll cycle takes ~2.3 s, so a scripted sprite change visibly lagged. A real change to a switch, variable, self switch or actor state therefore raises the budget to `commonEventBoostMs` for `commonEventBoostFrames`, cutting the cycle to ~0.47 s (the 1/16 rate this replaced was ~0.53 s). Steady-state polling cannot hold the boost on, because a poller's own writes are no-ops and the hook compares the value before and after.

Common events listed in `uncappedCommonEvents` (ids or names) bypass the budget and run to completion every frame; `DASH` (`CE#88`) is there by default because it is short and drives movement speed. The round-robin cursor hands the first turn to the next *eligible* event each frame: advancing by one raw slot would give the neighbour of every skipped slot two turns per cycle, while advancing to whichever event last used budget would starve one that only ever received another's leftovers.
 - **Chase Short-Circuit:** Short-circuited `YEP_EventChasePlayer` (`updateSelfMovement`/`updateAlert`) on inert fixed events.
 - **O(1) Event Occupancy:** Vanilla `eventsXyNt()` filters every map event per call, and `canPass()` calls it for each move attempt — the player's own movement, every self-moving event, and ~2,000 times per A* search. A persistent tile -> events hash replaces the scan, kept exact by updating the two affected buckets whenever an event changes tile or through-ness (`setPosition`, `copyPosition`, `locate`, `moveStraight`, `moveDiagonally`, `jump`, `setThrough`) and dropped on `setupEvents`. Previously the hash was a snapshot rebuilt inside `findDirectionTo`, which left every other caller on the O(N) path.
 - **Guard Pathfinding Fix:** Caps `Game_Event.prototype.searchLimit` to `8` and adds a short `_stopCount` cooldown when a chasing guard is blocked.
 - **Clean `updateMove`:** Restores `Game_CharacterBase.prototype.updateMove` without `TerraxLighting.js`'s per-frame `note.split(" ")` (the native lightmap reads `_realX`/`_realY` directly).
 - **Realtime Movement Scaling:** `SceneManager.updateMain` tracks smoothed delta time (`_vitaSpeedScale`, clamped `1.0–2.2×`) and scales `Game_CharacterBase.distancePerFrame`, `animationWait`, and `Scene_Base.fadeSpeed`.
 - **Heavy Plugin Disables:** Skips `YEP_KeyboardConfig` boot-time scan (`DataManager.processKeyConfigCommentTags`), disables `MrTS_DarkRoomCovers`, `VE_FogAndOverlay`, and `FilterController.updateTKMfilters` while keeping plugin commands/variables intact.

### [debug.js](../src/shim/debug.js)

 - **Diagnostics:** Logs 60-frame `Perf` (with `[WAITING: ...]` image load diagnostics), `[BootProf]`, `[SceneProf]`, `SMProf`, `MapProf`/`EvProf`, and `SceneManager.goto` heap/canvas stats.
 - **Shortcut:** Binds Vita `Select` / desktop `F5` (`keyCode 116`) to open `Scene_Save`.
 - **Note:** The per-phase timers inside `SceneManager.changeScene` (`memory.js`) and `SceneManager.updateMain` (`gameplay.js`) stay inline in those functions, because a wrapper cannot measure phases inside a replaced function. Both read `FH.flags.profile` once at patch time, so `profile: false` skips their `__native.now()` calls and logging entirely.
