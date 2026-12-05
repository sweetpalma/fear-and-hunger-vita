# Fear & Hunger (PS Vita Port)

A native build of **Fear & Hunger** (RPG Maker MV v1.4.1) for PS Vita, powered by **Static Hermes** AOT compiler.

## Features

- **The complete game:** All 169 maps, the complete event database, and all 46 active plugins run as shipped. Nothing was rewritten, simplified, or cut.
- **Static Recompilation:** The entire RPG Maker MV codebase is compiled to native ARM code instead of running through a browser engine.
- **Native Rendering:** Hardware-accelerated batched tilemap, sprite, and lighting renderers, paired with a native event interpreter.
- **Optimized Assets:** Multi-threaded texture decoding, background OGG audio streaming, and a deduplicated compressed single-file `game.pak`.

## Installation

- Download the latest release.
- Copy `game.pak` to `ux0:data/funger/`.
- Install `funger.vpk` on your Vita.
- Enjoy!

## Development

Pull requests and bug reports are highly encouraged! Feel free to open an issue or submit a PR if you run into any problems or want to contribute improvements.

### Docker Compose

Unpack the legal copy of the game ([Fear & Hunger v1.4.1](https://mirohaver.itch.io/fear-hunger)) into `/data/game/`, then run:

```bash
docker compose run --rm bundle # game resources
docker compose run --rm vita   # game interpreter
```

You could also make a build with a built-in profiler:

```bash
docker compose run --rm vita --debug
```

## License

The port's own code is distributed under the **GNU General Public License v3.0** ([LICENSE](LICENSE)), with an additional permission allowing it to be combined with the RPGMV runtime, its plugins, and the game's assets ([LICENSE.ADDITION](LICENSE.ADDITION)).

This is an unofficial, non commercial fan port. It is not affiliated with, authorized by, or endorsed by Miro Haverinen, Happy Paintings, Gotcha Gotcha Games, Kadokawa Corporation, or Sony Interactive Entertainment.
