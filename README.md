# Fear & Hunger — QuickJS Native Runtime (macOS & PS Vita)

A lightweight C++17 + **QuickJS** + **SDL2** runtime that executes RPG Maker MV (`rpg_*.js` + plugins) natively without Chromium/NW.js or `pixi.js`, targeting both **macOS** (for fast development/testing) and **PS Vita** (`.vpk` via VitaSDK).

## Architecture
- **JS Engine:** Embedded `quickjs-ng` (`third_party/quickjs`) running the game's original `rpg_*.js` scripts and active plugins, with a 160 MB heap cap on PS Vita.
- **Native Canvas2D (`src/canvas2d.cpp`):** Software RGBA8888 surface using `stb_image` (PNG/JPG) and `stb_truetype` (`Eczar-Regular.ttf`), supporting gradients, compositing (`TerraxLighting`), and outlined text.
- **Hardware 2D Renderer (`src/renderer.cpp`):** `SDL_Renderer` (Metal/OpenGL on macOS, `vitaGL` on PS Vita) with a 64 MB LRU VRAM texture cache to stay comfortably inside the Vita's 128 MB VRAM.
- **Audio (`src/audio.cpp`):** `SDL_Audio` + `stb_vorbis` Ogg Vorbis mixer.
- **JS/DOM/PIXI Shim (`src/shim/bootstrap.js`):** Minimal DOM, `XMLHttpRequest`, `localStorage`, `RegExp.$1..$9` polyfill (for Yanfly `YEP_*` plugins), and a native-backed `PIXI` v4 scene graph.

---

## 1. Prepare Game Assets (Single-File `game.pak` Recommended for PS Vita)
From your legally owned copy in `data/game/www/`, generate a clean, decrypted bundle and pack all ~2,811 files into a **single `build/game.pak` file** (leaves `data/game/` untouched):

```bash
python3 tools/prep_assets.py --pack build/game.pak
```

Packing into `game.pak` turns 2,811 small files into **1 single file** for fast USB/FTP transfer to the Vita and faster runtime loading with zero decompression overhead.

---

## 2. Build & Run on macOS
```bash
cmake -S . -B build/macos \
  -DCMAKE_MAKE_PROGRAM=/Library/Developer/CommandLineTools/usr/bin/make \
  -DCMAKE_C_COMPILER=/Library/Developer/CommandLineTools/usr/bin/clang \
  -DCMAKE_CXX_COMPILER=/Library/Developer/CommandLineTools/usr/bin/clang++ \
  -DCMAKE_OSX_SYSROOT=/Library/Developer/CommandLineTools/SDKs/MacOSX.sdk \
  -DCMAKE_BUILD_TYPE=Release
cmake --build build/macos -j8

# Play interactively:
./build/macos/fear_and_hunger

# Or run a headless smoke test & capture a frame:
./build/macos/fear_and_hunger --headless --frames 1150 --dump-frame build/title.bmp
```

---

## 3. Build for PS Vita (`.vpk`)
Requires Docker running locally (pulls `vitasdk/vitasdk:latest`):

```bash
chmod +x tools/build_vita.sh
./tools/build_vita.sh
```

Output: `build/vita/FearAndHunger.vpk`

### Installing on PS Vita / Vita3K
1. Install `build/vita/FearAndHunger.vpk` via VitaShell (or Vita3K).
2. Copy the single file `build/game.pak` to `ux0:data/fearandhunger/game.pak` on your Vita (no need to copy the 2,800+ loose files!).
3. Save data is written to `ux0:data/fearandhunger/save/`.

### PS Vita Controls
| Vita Button | RPG Maker MV Action |
|---|---|
| D-Pad | Move / Navigate |
| Cross (×) | Confirm / Interact (`Z`) |
| Circle (○) | Cancel / Back (`X`) |
| Triangle (△) / Start | Menu (`Esc`) |
| Square (□) | Dash (`Shift`) |
| L / R | Page Up / Page Down |
