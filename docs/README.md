# Technical Documentation (Fear & Hunger Vita)

This directory contains technical documentation, system architecture references, and findings gathered during the development, optimization, and porting of Fear & Hunger to PS Vita.

## Documentation Index

- [`ARCHITECTURE.md`](ARCHITECTURE.md):
  Runtime architecture: design rationale, component breakdown, `FHPAK001` archive and `FHT2` / `FHTX` texture formats, memory management, and PS Vita performance optimizations.

- [`SHIMS.md`](SHIMS.md):
  Reference for the six JS shim modules (`src/shim/01_env.js`..`06_runtime_loop.js`): browser environment, Canvas2D, DOM, native-backed PIXI, MV patches, and the runtime loop.

- [`HERMES.md`](HERMES.md):
  Static Hermes PS Vita port: portability patch set, linker and runtime notes, lexical `eval()` patching, build instructions, and hardware verification status.

- [`RESOURCES.md`](RESOURCES.md):
  Asset audit, `tools/bundle.py` pipeline, and Vita memory budget.
