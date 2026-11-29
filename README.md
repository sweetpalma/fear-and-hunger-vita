# Fear & Hunger — PS Vita Port (Static Hermes AOT)

Native PS Vita (and macOS desktop) runtime for **Fear & Hunger** (RPG Maker MV v1.4.1), powered by **Static Hermes (`shermes`)** ahead-of-time JavaScript-to-C compilation + SDL2 / vitaGL.

All 55 JavaScript modules (browser/PIXI shim + RPG Maker MV core + all 46 enabled plugins) are compiled ahead-of-time to native C/ARMv7 and linked directly into `eboot.bin`.

## Project Layout

```text
docker-compose.yml           # One-command asset packing & PS Vita VPK builds
docker/
  bundle.Dockerfile          # Minimal Alpine image to decrypt assets & build build/game.pak
  hermes-vita.Dockerfile     # vitasdk + Static Hermes AOT cross-compile SDK (/opt/hermes-vita)
src/
  main.cpp                   # Entry point, dedicated 48 MB HermesHeap pool, SDL2/Vita input loop
  platform.{h,cpp}           # Paths, logging, game.pak VFS
  renderer.{h,cpp}           # SDL2 / vitaGL 24 MB LRU texture cache, quad renderer & GPU lightmap
  tilemap_renderer.{h,cpp}   # Batched Direct GPU Tilemap renderer (autotiles, shadows, animations)
  image_loader.{h,cpp}       # 2-thread async image decode pool (.fhtex / .png)
  canvas2d.{h,cpp}           # Lazy-allocated Canvas2D, FHT2/FHTX LZ4 decoder, cached stb_truetype text
  audio.{h,cpp}              # stb_vorbis + SDL2 audio mixer
  hermes/
    runtime.{h,cpp}          # HermesRuntime lifecycle, AOT SHUnit loader, frame/input dispatch
    bindings_*.cpp           # JSI __native bindings (fs, canvas, render, audio)
    vita_compat/             # PS Vita OSCompat + minimal patch for facebook/hermes (static_h)
  shim/
    01_env.js .. 06_runtime_loop.js  # Modular browser/Canvas2D/PIXI/MV shim (AOT-compiled)
  vendor/
    stb/                     # stb_image, stb_truetype, stb_vorbis
tools/
  js_compile.py              # Bundles src/shim + compiles all 55 JS units to C via shermes
  js_patch.py                # Lexical eval() -> new Function() rewrites for Hermes
  bundle.py                  # Decrypts data/game/www and packs build/game.pak
  build_macos.sh             # Native macOS build script
  setup_hermes_macos.sh      # Optional: builds local Static Hermes for native macOS dev
```

## Documentation

- [docs/ARCHITECTURE.md](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docs/ARCHITECTURE.md) — Runtime architecture, `FHPAK001` / `FHT2` formats, memory management, and Vita optimizations
- [docs/SHIMS.md](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docs/SHIMS.md) — Reference for all six JS shim modules (`src/shim/01_env.js`..`06_runtime_loop.js`)
- [docs/HERMES.md](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docs/HERMES.md) — Static Hermes PS Vita port, linker notes, and `eval()` patching
- [docs/RESOURCES.md](file:///Users/palma/Documents/GitHub/personal/fear-and-hunger/docs/RESOURCES.md) — Asset audit, `bundle.py` pipeline, and Vita memory budget

## Quick Start (Docker Compose)

Place your legal copy of *Fear & Hunger* in `data/game/www/`, then:

### 1. Pack `build/game.pak` (Alpine container, one-time)
```bash
docker compose run --rm bundle
```

### 2. Build `build/vita_sh/FearAndHunger.vpk`
```bash
docker compose run --rm vita
```

### 3. Build both in one command
```bash
docker compose up
```

### 4. Install on PS Vita
1. Install `build/vita_sh/FearAndHunger.vpk` via VitaShell.
2. Copy `build/game.pak` to `ux0:data/fearandhunger/game.pak`.

---

## Native macOS Playtesting (Optional)
Docker targets Linux/PS Vita; if you want to run or debug natively on macOS:
```bash
./tools/setup_hermes_macos.sh   # one-time
./tools/build_macos.sh
./build/macos_sh/fear_and_hunger --pak build/game.pak
```
