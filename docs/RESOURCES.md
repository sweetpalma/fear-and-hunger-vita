# Resources & Assets (Fear & Hunger Vita)

This document records the asset structure, plugin surface, memory footprint, and preprocessing pipeline for porting **Fear & Hunger (v1.4.1)** to PS Vita.

## 1. Source Distribution

Total desktop `/www/` size is **~830 MB**:

 - **`/img/`:**
   - **Size:** 482 MB
   - **Contents & Notes:** 2,074 `.rpgmvp` encrypted PNGs + loose `.png` + stray `.psd` files. Largest subdirs: `sv_actors` (220 MB, 16-bit + half-res `MVT2`), `characters` (68 MB), `tilesets` (63 MB), `pictures` (51 MB), `enemies` (31 MB), `battlebacks2` (18 MB), `animations` (11 MB), `parallaxes` (9.4 MB), `faces` (6.3 MB).
 - **`/audio/`:**
   - **Size:** 200 MB
   - **Contents & Notes:** 433 `.rpgmvo` encrypted Ogg Vorbis files (`bgm`, `bgs`, `me`, `se`) + stray `.xmp` metadata.
 - **`/data/`:**
   - **Size:** 138 MB
   - **Contents & Notes:** **169 maps** (`Map001.json`..`Map184.json`, up to 2.0 MB each) + 13 core database JSONs (19.24 MB combined).
 - **`/js/`:**
   - **Size:** 6.3 MB
   - **Contents & Notes:** RPG Maker MV core (`rpg_core.js`..`rpg_windows.js`), `pixi.js` v4.5.4 (1.2 MB — **unused** by our native runtime), `lz-string.js`, and 66 plugin files (55 JS units AOT-compiled into `eboot.bin`).
 - **`/movies/`:**
   - **Size:** 2.2 MB
   - **Contents & Notes:** `intro.webm` (VP8/VP9 WebM intro video — currently skipped).
 - **`/fonts/`:**
   - **Size:** 1.8 MB
   - **Contents & Notes:** `Eczar-Regular.ttf` (309 KB, primary game font) and `mplus-1m-regular.ttf` (1.54 MB).

## 2. Database Footprint

 - **`Troops.json`:**
   - **Raw Size:** 12.50 MB
   - **Notes:** **250,210 event commands** across 221 troops. Split into `data/troops/<id>.json` for on-demand LRU loading (8 cached).
 - **`CommonEvents.json`:**
   - **Raw Size:** 5.75 MB
   - **Notes:** **111,001 event commands** across 316 common events. Split into `data/common_events/<id>.json` + `CommonEvents_meta.json` (`2 MB` byte-budgeted LRU).
 - **`Tilesets.json`:**
   - **Raw Size:** 0.68 MB
   - **Notes:** Loaded at boot.
 - **`Animations.json`:**
   - **Raw Size:** 0.39 MB
   - **Notes:** Loaded at boot.
 - **`Enemies.json`:**
   - **Raw Size:** 0.32 MB
   - **Notes:** Loaded at boot.
 - **`Skills.json`:**
   - **Raw Size:** 0.14 MB
   - **Notes:** Loaded at boot.
 - **`Items.json`:**
   - **Raw Size:** 0.09 MB
   - **Notes:** Loaded at boot.
 - **`System.json`:**
   - **Raw Size:** 0.07 MB
   - **Notes:** Loaded at boot (`hasEncryptedImages`/`hasEncryptedAudio` patched to `false`).
 - **`Classes.json`, `States.json`, `Armors.json`, `Weapons.json`, `Actors.json`:**
   - **Raw Size:** 0.15 MB combined
   - **Notes:** Loaded at boot.

## 3. Code Footprint

### Game Core

 - **PIXI v4:** `Container`, `Sprite`, `Texture`, `BaseTexture`, `RenderTexture`, `Rectangle`, `Point`, `Graphics`, `extras.TilingSprite`, `extras.PictureTilingSprite`, `tilemap.*`, `filters.*`, `blendModes`, `SCALE_MODES`, `WRAP_MODES`, `GC_MODES`, `RENDERER_TYPE`.
 - **Canvas2D (`context.*`):** `fillStyle`, `strokeStyle`, `fillRect`, `strokeRect`, `clearRect`, `drawImage`, `globalAlpha`, `globalCompositeOperation`, `save`/`restore`, `createLinearGradient`, `createRadialGradient`, `beginPath`/`arc`/`rect`/`fill`/`stroke`/`clip`, `font`, `textAlign`, `textBaseline`, `measureText`, `fillText`, `strokeText`, `getImageData`, `putImageData`.
 - **Node `require()`:** `fs`, `path`, `nw.gui` (stubbed), `./js/libs/greenworks` (disabled).

### Game Plugins

 - **Disabled for Vita:**

   - `Archeia_Steamworks` & `OrangeGreenworks` (require native desktop Steam DLL `greenworks-win64.node`).
   - `physical_attack_animation` (original plugin bug: runs `eval("[object Object]")`).

 - **Notable Heavy Plugins:**

   - Combat: `YEP_BattleEngineCore` (180 KB), `Olivia_OctoBattle` (353 KB), `YEP_BuffsStatesCore`, `YEP_DamageCore`, `YEP_BaseParamControl`, `YEP_X_CriticalControl`, `YEP_Taunt`, `Galv_ExAgiTurn`, `WeaponSkill`, `HIME_*` battle hooks.
   - UI & Menus: `YEP_MainMenuManager`, `YEP_OptionsCore`, `YEP_StatusMenuCore`, `YEP_ItemSynthesis`, `YEP_MessageCore`, `YEP_GabWindow`, `GALV_BustMenu`, `DreamX_ChoiceHelp`, `DK_Name_Input`.
   - Visuals & Lighting: `TerraxLighting` (67 KB), `FilterController` (149 KB), `VE_BasicModule`, `VE_FogAndOverlay`.
   - Timing & Input: `TDDP_FluidTimestep`, `TDDP_ManageDashing`, `YEP_ButtonCommonEvents`, `YEP_KeyboardConfig` (boot common-event scan skipped), `YEP_EventChasePlayer`, `YEP_StopMapMovement`, `HIME_PreTitleEvents`, `Community_Basic` (816×624 resolution).

## 4. Bundler Pipeline

What it does:

 - Decrypts 2,074 `.rpgmvp` → `.png` and 433 `.rpgmvo` → `.ogg` using system `encryptionKey`.
 - Strips 46 non-runtime junk files (`.psd`, `.xmp`, `.node`, `.DS_Store`, `__MACOSX`, `js_copies`) saving 6.4 MB.
 - Patches `System.json` (`hasEncryptedImages: false`, `hasEncryptedAudio: false`) and disables some plugins in `plugins.js`.
 - Splits `Troops.json` (221 files), `CommonEvents.json` (316 files), and large `MapXXX.json` event command lists (**6,125** files under `data/map_scripts/`) for on-demand LRU loading.
 - Repacks .PNG files to LZ4:
   - **MVT2:** across `animations`, `battlebacks1/2`, `characters`, `enemies`, `faces`, `parallaxes`, `pictures`, `sv_actors`, `tilesets`, `titles1/2` — with **269** giant `> 1024 px` sheets in `sv_actors`, `pictures`, and `enemies` automatically half-res downscaled (`0x100` flag, **8×** less RAM/VRAM).
   - **MVTX:** for `img/system/` to keep UI windowskin gradients crisp.
 - Packs all **9,471** files (packing `.mvtex` instead of the replaced `.png`) into a single `MVPAK001` archive.

## 5. Vita Memory Budget & Future Optimizations

### Measured Runtime Footprint on PS Vita

 - **Main Thread Stack:** 4 MB (`sceUserMainThreadStackSize`, `mv_config::kVitaMainThreadStackBytes`).
 - **Dedicated `HermesHeap` Pool:** **64 MB** usable / **68 MB** reserved with 4 MB alignment slack (`sceKernelAllocMemBlock`, allocated before `vitaGL`/SDL2; HadesGC init and max both `64 MB`, `mv_config::kHermesHeapBytes`)
   - `Scene_Boot`: ~2.5 MB
   - `Scene_Title`: ~10.3 MB
   - Dense dungeon maps & combat: **~18–39 MB**
 - **Newlib Heap:** **40 MB** (`_newlib_heap_size_user`, `mv_config::kVitaNewlibHeapBytes`) for C++ runtime, STL structures, audio buffers, and small (`< 4 KB`) allocations.
 - **Isolated CanvasPool Memblock:** **64 MB** (`mv_config::kVitaCanvasPoolBytes`, `src/native/gfx/pixel_pool.cpp`) coalescing boundary-tag allocator exclusively for `Canvas2D` and `ImageLoader` pixel buffers (`>= 4 KB`), preventing large textures from fragmenting Newlib's `dlmalloc` arena (file-backed CPU pixels are still immediately evicted after GPU upload and auto-unloaded above `24 MB` or on OOM).
   - **Lifetime Split:** decoded file images at or above `kPoolSplitBytes` allocate from the top of the pool down, everything else from the bottom up. The two classes have opposite lifetimes — sheets churn per map load, while window and text buffers last a scene and run to hundreds live.
   - **Diagnostics:** `MemProf` / `MemHist` log the pool, Newlib `mallinfo` and per-class size/lifetime histograms on allocation failure, on each 1 MB arena step, and every 30 s; spills `>= 64 KB` get their own line.
 - **Worker Threads:** 2 async image decode threads × 256 KB stack + 1 async OGG audio streamer thread × 256 KB stack.
 - **Image Cache LRU Budget:** 6 MPix (plus deterministic `SceneManager.changeScene` window teardown keeping `img/system/` and 8 recent tilesets).
 - **GPU VRAM Texture Cache Budget:** **18 MB** LRU (`mv_config::kMaxVramBytes`, with OOM eviction retry inside Vita's 128 MB VRAM).

### Potential Further Optimizations

 - **Re-encode Large BGM OGGs:**
   - Re-encoding large tracks to 96–128 kbps mono/stereo would cut `game.pak` size even further (runtime audio RAM is already ~0.5–1.3 MB via async PCM ring-buffer streaming in `src/native/audio/audio.cpp`).
 - **Boot Notetag Optimization (`MainLoop tick #0`):**
   - Profiling and caching Yanfly database notetag regex passes at `DataManager.loadDatabase()` could cut initial boot time further.

## 6. External Dependencies & Tooling

- **Static Hermes**: MIT-licensed AOT JS compiler & VM, built into the `fear-and-hunger-vita` Docker image via [build-vita.dockerfile](../build-vita.dockerfile).
- **STB single-header libraries** (`src/native/vendor/stb`): `stb_image.h`, `stb_truetype.h`, `stb_vorbis.c` (Public Domain / MIT).
- **SDL2, libpng, zlib** (bundled in `vitasdk/vitasdk` Docker image with `vitaGL` for PS Vita).
- **Pillow + numpy + lz4 + ffmpeg** (in [build-bundle.dockerfile](../build-bundle.dockerfile)) for `MVT2`/`MVTX` pre-decoding, `MVZ4` JSON compression, and 44.1 kHz OGG transcoding; C++ decompression uses a zero-dependency inline LZ4 raw-block decoder in [src/native/platform/lz4_block.h](../src/native/platform/lz4_block.h).
