# Resources & Asset Audit — Fear & Hunger (RPG Maker MV)

This document records the asset structure, plugin surface, memory footprint, and preprocessing pipeline for porting *Fear & Hunger* (v1.4.1) from its desktop NW.js distribution (`data/game/www/`) to PS Vita.

---

## 1. Source Distribution Breakdown (`data/game/www/`)

Total desktop `www/` size: **~830 MB** (prepared `game.pak`: **469 MB**, **9,471** indexed entries — **43% smaller** than the raw desktop distribution thanks to 16-bit/half-res `FHT2` LZ4 textures).

| Directory | Size | Contents & Notes |
|---|---|---|
| `img/` | 482 MB | 2,074 `.rpgmvp` encrypted PNGs + loose `.png` + stray `.psd` files. Largest subdirs: `sv_actors` (220 MB, 16-bit + half-res `FHT2`), `characters` (68 MB), `tilesets` (63 MB), `pictures` (51 MB), `enemies` (31 MB), `battlebacks2` (18 MB), `animations` (11 MB), `parallaxes` (9.4 MB), `faces` (6.3 MB). |
| `audio/` | 200 MB | 433 `.rpgmvo` encrypted Ogg Vorbis files (`bgm`, `bgs`, `me`, `se`) + stray `.xmp` metadata. |
| `data/` | 138 MB | **169 maps** (`Map001.json`..`Map184.json`, up to 2.0 MB each) + 13 core database JSONs (19.24 MB combined). |
| `js/` | 6.3 MB | RPG Maker MV core (`rpg_core.js`..`rpg_windows.js`), `pixi.js` v4.5.4 (1.2 MB — **unused** by our native runtime), `lz-string.js`, and 66 plugin files (55 JS units AOT-compiled into `eboot.bin`). |
| `movies/` | 2.2 MB | `intro.webm` (VP8/VP9 WebM intro video — currently skipped). |
| `fonts/` | 1.8 MB | `Eczar-Regular.ttf` (309 KB, primary game font) and `mplus-1m-regular.ttf` (1.54 MB). |

### Encryption Format
`System.json` sets `hasEncryptedImages: true` and `hasEncryptedAudio: true` with a 32-hex-char (16-byte) `encryptionKey`:
- `.rpgmvp` / `.rpgmvo` files begin with a 16-byte fake `RPGMV` header, followed by the original `.png` / `.ogg` payload whose first 16 bytes are XOR'd with `encryptionKey`.
- Note: `$sacrifice1.rpgmvp` decrypts to a non-PNG image format (handled transparently by `stb_image`).

---

## 2. Core Database JSON Footprint

| File | Raw Size | Notes |
|---|---|---|
| `Troops.json` | 12.50 MB | **250,210 event commands** across 221 troops. Split into `data/troops/<id>.json` for on-demand LRU loading (8 cached). |
| `CommonEvents.json` | 5.75 MB | **111,001 event commands** across 316 common events. Split into `data/common_events/<id>.json` + `CommonEvents_meta.json` (128 cached). |
| `Tilesets.json` | 0.68 MB | Loaded at boot. |
| `Animations.json` | 0.39 MB | Loaded at boot. |
| `Enemies.json` | 0.32 MB | Loaded at boot. |
| `Skills.json` | 0.14 MB | Loaded at boot. |
| `Items.json` | 0.09 MB | Loaded at boot. |
| `System.json` | 0.07 MB | Loaded at boot (`hasEncryptedImages`/`hasEncryptedAudio` patched to `false`). |
| `Classes.json`, `States.json`, `Armors.json`, `Weapons.json`, `Actors.json` | 0.15 MB combined | Loaded at boot. |

---

## 3. Plugin & API Surface Audit

### Enabled Plugins (48 in original `plugins.js` → 46 active in AOT build)
- **Disabled for Vita:**
  - `Archeia_Steamworks` & `OrangeGreenworks` (require native desktop Steam DLL `greenworks-win64.node`).
  - `physical_attack_animation` (original plugin bug: runs `eval("[object Object]")`).
- **Notable Heavy Plugins:**
  - Combat: `YEP_BattleEngineCore` (180 KB), `Olivia_OctoBattle` (353 KB), `YEP_BuffsStatesCore`, `YEP_DamageCore`, `YEP_BaseParamControl`, `YEP_X_CriticalControl`, `YEP_Taunt`, `Galv_ExAgiTurn`, `WeaponSkill`, `HIME_*` battle hooks.
  - UI & Menus: `YEP_MainMenuManager`, `YEP_OptionsCore`, `YEP_StatusMenuCore`, `YEP_ItemSynthesis`, `YEP_MessageCore`, `YEP_GabWindow`, `GALV_BustMenu`, `DreamX_ChoiceHelp`, `DK_Name_Input`.
  - Visuals & Lighting: `TerraxLighting` (67 KB; software lightmask replaced by Native GPU `204×156` lightmap + `64×64` additive radial glow in `src/renderer.cpp`), `FilterController` (149 KB), `VE_BasicModule`, `VE_FogAndOverlay`.
  - Timing & Input: `TDDP_FluidTimestep`, `TDDP_ManageDashing`, `YEP_ButtonCommonEvents`, `YEP_KeyboardConfig` (boot common-event scan skipped), `YEP_EventChasePlayer`, `YEP_StopMapMovement`, `HIME_PreTitleEvents`, `Community_Basic` (816×624 resolution).

### API Surface Used Across Core + Active Plugins
- **PIXI v4:** `Container`, `Sprite`, `Texture`, `BaseTexture`, `RenderTexture`, `Rectangle`, `Point`, `Graphics`, `extras.TilingSprite`, `extras.PictureTilingSprite`, `tilemap.*`, `filters.*`, `blendModes`, `SCALE_MODES`, `WRAP_MODES`, `GC_MODES`, `RENDERER_TYPE`.
- **Canvas2D (`context.*`):** `fillStyle`, `strokeStyle`, `fillRect`, `strokeRect`, `clearRect`, `drawImage`, `globalAlpha`, `globalCompositeOperation`, `save`/`restore`, `createLinearGradient`, `createRadialGradient`, `beginPath`/`arc`/`rect`/`fill`/`stroke`/`clip`, `font`, `textAlign`, `textBaseline`, `measureText`, `fillText`, `strokeText`, `getImageData`, `putImageData`.
- **Node `require()`:** `fs`, `path`, `nw.gui` (stubbed), `./js/libs/greenworks` (disabled).

---

## 4. Asset Preparation Pipeline (`tools/bundle.py`)

Run via Docker Compose (includes `Pillow`, `numpy`, and `lz4` for `FHT2`/`FHTX` pre-decoding):
```bash
docker compose run --rm bundle
```

What it performs (without modifying `data/game/`):
1. Decrypts 2,074 `.rpgmvp` → `.png` and 433 `.rpgmvo` → `.ogg` using `System.json`'s `encryptionKey`.
2. Strips 46 non-runtime junk files (`.psd`, `.xmp`, `.node`, `.DS_Store`, `__MACOSX`, `js_copies`) saving 6.4 MB.
3. Patches `System.json` (`hasEncryptedImages: false`, `hasEncryptedAudio: false`) and disables desktop/broken plugins in `plugins.js`.
4. Splits `Troops.json` (221 files), `CommonEvents.json` (316 files), and large `MapXXX.json` event command lists (**6,125** files under `data/map_scripts/`) for on-demand LRU loading.
5. **Pre-decodes all 2,074 PNGs → LZ4 `.fhtex`:**
   - **2,058 `FHT2` (16-bit `RGB565`/`RGBA4444`)** across `animations`, `battlebacks1/2`, `characters`, `enemies`, `faces`, `parallaxes`, `pictures`, `sv_actors`, `tilesets`, `titles1/2` — with **269** giant `> 1024 px` sheets in `sv_actors`, `pictures`, and `enemies` automatically half-res downscaled (`0x100` flag, **8×** less RAM/VRAM).
   - **16 `FHTX` (32-bit `RGBA8888`)** for `img/system/` to keep UI windowskin gradients crisp.
6. Packs all **9,471** files (packing `.fhtex` instead of the replaced `.png`) into a single `FHPAK001` archive at [build/game.pak](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/build/game.pak) (**469 MB**).

---

## 5. PS Vita Memory Budget & Future Optimization Ideas

### Measured Runtime Footprint on PS Vita
- **Main Thread Stack:** 4 MB (`sceUserMainThreadStackSize`)
- **Dedicated `HermesHeap` Pool:** **48 MB** (`sceKernelAllocMemBlock`, allocated before `vitaGL`/SDL2; `24 MB` init / `48 MB` max HadesGC cap)
  - `Scene_Boot`: ~2.5 MB
  - `Scene_Title`: ~10.3 MB
  - Dense dungeon maps & combat: **~15–30 MB**
- **`newlib` Heap:** **120 MB** (`_newlib_heap_size_user`) for C++ runtime, mutable `Canvas2D` surfaces (0 bytes when empty/cleared), and temporary image decode buffers (immediately evicted from CPU RAM after GPU upload for file-backed textures)
- **Worker Threads:** 2 async image decode threads × 256 KB stack
- **JS `ImageCache` LRU Budget:** 6 MPix (plus deterministic `SceneManager.changeScene` window teardown + LRU trim keeping `img/system/` and 8 recent tilesets)
- **GPU VRAM Texture Cache Budget:** 24 MB LRU (with OOM eviction retry inside Vita's 128 MB VRAM)

### Potential Further Optimizations
1. **Enable & Stream OGG Audio on Vita:**
   - Audio is currently stubbed on Vita (`audio.init(true)` in `src/main.cpp`) while isolating graphics/gameplay. Streaming long BGM tracks directly from `stb_vorbis` in the audio callback will avoid decoding full tracks into RAM (saving 10–30 MB per BGM).
2. **Re-encode Large BGM OGGs:**
   - Re-encoding large `audio/bgm/` tracks to 96–128 kbps mono/stereo would cut `game.pak` even further below 469 MB.
3. **Boot Notetag Optimization (`MainLoop tick #0`):**
   - Profiling and caching Yanfly database notetag regex passes at `DataManager.loadDatabase()` could cut initial boot time (~6.6 s) further.
4. **Intro Video Playback (`movies/intro.webm`):**
   - Transcode `intro.webm` to Vita hardware-decodable H.264 MP4 (`sceAvPlayer`) during `bundle.py` if full intro playback is desired.

---

## 6. External Dependencies & Tooling
- **Static Hermes** (`facebook/hermes`, `static_h` branch): MIT-licensed AOT JS → C compiler & VM, built into the `fear-and-hunger-vita` Docker image via [docker/hermes-vita.Dockerfile](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docker/hermes-vita.Dockerfile).
- **stb single-header libraries** (`src/vendor/stb`): `stb_image.h`, `stb_truetype.h`, `stb_vorbis.c` (Public Domain / MIT).
- **SDL2, libpng, zlib** (Homebrew on macOS; bundled in `vitasdk/vitasdk` Docker image with `vitaGL` for PS Vita).
- **Pillow + numpy + lz4** (in [docker/bundle.Dockerfile](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docker/bundle.Dockerfile)) for `FHT2`/`FHTX` pre-decoding; C++ decompression uses a zero-dependency inline LZ4 raw-block decoder in [src/canvas2d.cpp](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/src/canvas2d.cpp).
