# Fear & Hunger (PS Vita Port)

A native build of **Fear & Hunger** for PS Vita.

## Features

- **The complete game:** All 169 maps, the complete event database, and all 46 active plugins run as shipped. Nothing was rewritten, simplified, or cut.
- **Static Recompilation:** The entire RPG Maker MV codebase is compiled to native ARM code instead of running through a browser engine.
- **Native Rendering:** Hardware-accelerated batched tilemap, sprite, and lighting renderers, paired with a native event interpreter.
- **Optimized Assets:** Multi-threaded texture decoding, background OGG audio streaming, and a deduplicated compressed single-file `game.pak`.

## Installation 

- Bundle `game.pak` from your own copy of the game (see section below).
- Copy `game.pak` to `ux0:data/funger/` on your Vita (create the folder if it doesn't exist).
- Download `funger.vpk` from the [latest release](https://github.com/sweetpalma/fear-and-hunger-vita/releases) and install it.
- Enjoy!

## Bundling

You need [Docker](https://docs.docker.com/get-started/get-docker/), [Git](https://git-scm.com/downloads), and a legally purchased copy of [Fear & Hunger (v1.4.1)](https://mirohaver.itch.io/fear-hunger). The process itself is pretty straightforward, just do the following in the command line:

**1. Get the source**

You need to clone this repository first.

```bash
git clone https://github.com/sweetpalma/fear-and-hunger-vita
cd fear-and-hunger-vita
```

**2. Add your game files**

Then, copy the game into `data/game/`, so that this file exists: 

```
data/game/www/data/System.json
```

**3. Bundle assets**

Finally, bundle the files. This produces the final `build/game.pak` archive.

```bash
docker compose run --rm bundle
```

## Development

Pull requests and bug reports are highly encouraged! Feel free to open an issue or submit a PR if you run into any problems or want to contribute improvements. See `docs` for the runtime architecture, shim reference, and Static Hermes port notes.

To build the interpreter, just run:

```
docker compose run --rm vita         # normal build
docker compose run --rm vita --debug # debug build (enables profiling)
```

## License

The port's own code is distributed under the **GNU General Public License v3.0** ([LICENSE](LICENSE)), with an additional permission allowing it to be combined with the RPGMV runtime, its plugins, and the game's assets ([LICENSE.ADDITION](LICENSE.ADDITION)).

This is an unofficial, non-commercial fan port. It is not affiliated with, authorized by, or endorsed by Miro Haverinen, Happy Paintings, Gotcha Gotcha Games, Kadokawa Corporation, or Sony Interactive Entertainment.

RPG Maker MV and its runtime code are the property of Kadokawa Corporation. Original game code and assets are the property of Miro Haverinen and Happy Paintings. All rights reserved.
