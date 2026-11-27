# Resources & Asset Audit — Fear & Hunger (RPG Maker MV)

This document records the asset structure, plugin surface, memory footprint, and preprocessing pipeline for porting *Fear & Hunger* (v1.4.1) from its desktop NW.js distribution (`data/game/www/`) to PS Vita.

---

## 1. Source Distribution Breakdown (`data/game/www/`)

Total desktop `www/` size: **~830 MB** (prepared `game.pak`: **818.3 MB**, 3,346 indexed entries).

| Directory | Size | Contents & Notes |
|---|---|---|
| `img/` | 482 MB | 2,074 `.rpgmvp` encrypted PNGs + loose `.png` + stray `.psd` files. Largest subdirs: `sv_actors` (220 MB), `characters` (68 MB), `tilesets` (63 MB), `pictures` (51 MB), `enemies` (31 MB), `battlebacks2` (18 MB), `animations` (11 MB), `parallaxes` (9.4 MB), `faces` (6.3 MB). |
| `audio/` | 200 MB | 433 `.rpgmvo` encrypted Ogg Vorbis files (`bgm`, `bgs`, `me`, `se`) + stray `.xmp` metadata. |
| `data/` | 138 MB | **169 maps** (`Map001.json`..`Map184.json`, up to 2.0 MB each) + 13 core database JSONs (19.24 MB combined). |
| `js/` | 6.3 MB | RPG Maker MV core (`rpg_core.js`..`rpg_windows.js`), `pixi.js` v4.5.4 (1.2 MB — **unused** by our native runtime), `lz-string.js`, and 66 plugin files. |
| `movies/` | 2.2 MB | `intro.webm` (VP8/VP9 WebM intro video). |
| `fonts/` | 1.8 MB | `Eczar-Regular.ttf` (309 KB, primary game font) and `mplus-1m-regular.ttf` (1.54 MB). |

### Encryption Format
`System.json` sets `hasEncryptedImages: true` and `hasEncryptedAudio: true` with a 32-hex-char (16-byte) `encryptionKey`:
- `.rpgmvp` / `.rpgmvo` files begin with a 16-byte fake `RPGMV` header, followed by the original `.png` / `.ogg` payload whose first 16 bytes are XOR'd with `encryptionKey`.
- Note: `$sacrifice1.rpgmvp` decrypts to a non-PNG image format (handled transparently by `stb_image`).

---

## 2. Core Database JSON Footprint

| File | Raw Size | Notes |
|---|---|---|
| `Troops.json` | 12.50 MB | **250,210 event commands** across 221 troops. Split into `data/troops/<id>.json` for lazy loading. |
| `CommonEvents.json` | 5.75 MB | **111,001 event commands** across 316 common events. Split into `data/common_events/<id>.json` + `CommonEvents_meta.json`. |
| `Tilesets.json` | 0.68 MB | Loaded at boot. |
| `Animations.json` | 0.39 MB | Loaded at boot. |
| `Enemies.json` | 0.32 MB | Loaded at boot. |
| `Skills.json` | 0.14 MB | Loaded at boot. |
| `Items.json` | 0.09 MB | Loaded at boot. |
| `System.json` | 0.07 MB | Loaded at boot (`hasEncryptedImages`/`hasEncryptedAudio` patched to `false`). |
| `Classes.json`, `States.json`, `Armors.json`, `Weapons.json`, `Actors.json` | 0.15 MB combined | Loaded at boot. |

---

## 3. Plugin & API Surface Audit

### Enabled Plugins (48 in original `plugins.js`)
- **Disabled for Vita/Non-Steam:** `Archeia_Steamworks` (requires native desktop Steam DLL `greenworks-win64.node`).
- **Notable Heavy Plugins:**
  - Combat: `YEP_BattleEngineCore` (180 KB), `Olivia_OctoBattle` (353 KB), `YEP_BuffsStatesCore`, `YEP_DamageCore`, `YEP_BaseParamControl`, `YEP_X_CriticalControl`, `YEP_Taunt`, `Galv_ExAgiTurn`, `HIME_*` battle hooks.
  - UI & Menus: `YEP_MainMenuManager`, `YEP_OptionsCore`, `YEP_StatusMenuCore`, `YEP_ItemSynthesis`, `YEP_MessageCore`, `YEP_GabWindow`, `GALV_BustMenu`, `DreamX_ChoiceHelp`, `DK_Name_Input`.
  - Visuals & Lighting: `TerraxLighting` (67 KB, Canvas2D radial gradients & compositing), `FilterController` (149 KB, PixiJS filters — toggleable via in-game *Filter Effects* option), `VE_BasicModule`, `VE_FogAndOverlay`.
  - Timing & Input: `TDDP_FluidTimestep`, `TDDP_ManageDashing`, `YEP_ButtonCommonEvents`, `YEP_KeyboardConfig`, `YEP_EventChasePlayer`, `YEP_StopMapMovement`, `HIME_PreTitleEvents`, `Community_Basic` (sets resolution to **816×624** and `ImageCache.limit = 10 MPix`).

### API Surface Used Across Core + All 48 Plugins
- **PIXI v4:** `Container`, `Sprite`, `Texture`, `BaseTexture`, `RenderTexture`, `Rectangle`, `Point`, `Graphics`, `extras.TilingSprite`, `extras.PictureTilingSprite`, `tilemap.*`, `filters.*`, `blendModes`, `SCALE_MODES`, `WRAP_MODES`, `GC_MODES`, `RENDERER_TYPE`.
- **Canvas2D (`context.*`):** `fillStyle`, `strokeStyle`, `fillRect`, `strokeRect`, `clearRect`, `drawImage`, `globalAlpha`, `globalCompositeOperation`, `save`/`restore`, `createLinearGradient`, `createRadialGradient`, `beginPath`/`arc`/`rect`/`fill`/`stroke`/`clip`, `font`, `textAlign`, `textBaseline`, `measureText`, `fillText`, `strokeText`, `getImageData`, `putImageData`.
- **Node `require()`:** `fs`, `path`, `nw.gui` (stubbed), `./js/libs/greenworks` (disabled).

---

## 4. Asset Preparation Pipeline (`tools/prep_assets.py`)

Run from the repository root:
```bash
python3 tools/prep_assets.py --pack build/game.pak
```

What it performs (without modifying `data/game/`):
1. Decrypts 2,074 `.rpgmvp` → `.png` and 433 `.rpgmvo` → `.ogg` using `System.json`'s `encryptionKey`.
2. Strips 46 non-runtime junk files (`.psd`, `.xmp`, `.node`, `.DS_Store`, `__MACOSX`, `js_copies`) saving 6.4 MB.
3. Patches `System.json` (`hasEncryptedImages: false`, `hasEncryptedAudio: false`) and disables `Archeia_Steamworks` in `plugins.js`.
4. Splits `Troops.json` (221 files) and `CommonEvents.json` (316 files) for on-demand LRU loading.
5. Packs all 3,346 files into a single `FHPAK001` archive at [build/game.pak](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/build/game.pak) (**818.3 MB**).

---

## 5. PS Vita Memory Budget & Future Optimization Ideas

### Measured Runtime Footprint
- **QuickJS Heap (boot, before DB):** 5.4 MB
- **QuickJS Heap (at `Scene_Title`, with lazy DB):** **22.4 MB** (down from 128.9 MB)
- **Newlib Heap Reservation:** 180 MB (QuickJS capped at 150 MB)
- **Main Thread Stack:** 4 MB (`sceUserMainThreadStackSize`)
- **VRAM Texture Cache Budget:** 64 MB LRU (inside Vita's 128 MB VRAM)

### Potential Further Optimizations
1. **Shrink `game.pak` size (818 MB → ~350–450 MB):**
   - `img/sv_actors` alone is 220 MB of uncompressed/32-bit PNGs; running `pngquant`/`oxipng` and re-encoding large BGM OGGs to 96–128 kbps mono/stereo would cut storage nearly in half with negligible quality loss on the Vita's 5" screen.
2. **Audio Streaming for BGM/BGS:**
   - Currently `audio.cpp` decodes an entire `.ogg` into PCM on `load()`. Streaming long BGM tracks directly from `stb_vorbis` in the audio callback would save 10–30 MB of RAM per loaded track.
3. **Intro Video Playback (`movies/intro.webm`):**
   - Transcode `intro.webm` to Vita hardware-decodable H.264 MP4 (`sceAvPlayer`) during `prep_assets.py` if full intro playback is desired.

---

## 6. External Dependencies & Tooling
- **QuickJS-NG** (`third_party/quickjs`): MIT-licensed embeddable ES2020+ JS engine.
- **stb single-header libraries** (`third_party/stb`): `stb_image.h`, `stb_truetype.h`, `stb_vorbis.c` (Public Domain / MIT).
- **SDL2** (Homebrew on macOS; bundled in `vitasdk/vitasdk` Docker image with `vitaGL` for PS Vita).
- **VitaSDK Docker** (`vitasdk/vitasdk:latest`): Used by [tools/build_vita.sh](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/tools/build_vita.sh) to cross-compile `eboot.bin` and package [build/vita/FearAndHunger.vpk](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/build/vita/FearAndHunger.vpk).
