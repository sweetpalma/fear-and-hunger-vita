# Technical Documentation (Fear & Hunger Vita)

This directory contains technical documentation, system architecture references, and findings gathered during the development, optimization, and porting of Fear & Hunger to PS Vita.

## Documentation Index

- [`ARCHITECTURE.md`](ARCHITECTURE.md):
  Runtime architecture: design rationale, component breakdown, `MVPAK001` archive and `MVT2` / `MVTX` texture formats, memory management, and PS Vita performance optimizations.

- [`SHIMS.md`](SHIMS.md):
  Reference for the JS shim: the `manifest.json` load order, the `MV` patch registry and its feature flags, and the ten modules in `src/shim/` (browser environment, Canvas2D/DOM, native-backed PIXI, MV core hooks, data/save, memory, render, gameplay, debug).

- [`HERMES.md`](HERMES.md):
  Static Hermes PS Vita port: portability patch set, linker and runtime notes, lexical `eval()` patching, build instructions, and hardware verification status.

- [`RESOURCES.md`](RESOURCES.md):
  Asset audit, `tools/bundle.py` pipeline, and Vita memory budget.
