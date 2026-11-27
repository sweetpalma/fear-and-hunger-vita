#!/usr/bin/env python3
"""Compile Fear & Hunger's shim + RPG Maker MV JS (core + enabled plugins)
ahead-of-time into C source files via Static Hermes (shermes).

Outputs into <out_dir>:
  - fh_*.c             (shermes-compiled C for bootstrap + each JS module)
  - aot_registry.c     (lookup table mapping rel_path -> SHUnitCreator)
  - aot_sources.cmake  (CMake list of generated .c files)
"""

import argparse
import json
import os
import re
import subprocess
import sys
from pathlib import Path

from js_patch import DISABLED_PLUGINS, PLUGIN_EVAL_PATCHES, apply_patches


CORE_SCRIPTS = [
    "js/libs/lz-string.js",
    "js/rpg_core.js",
    "js/rpg_managers.js",
    "js/rpg_objects.js",
    "js/rpg_scenes.js",
    "js/rpg_sprites.js",
    "js/rpg_windows.js",
    "js/main.js",
]


def sanitize_ident(name: str) -> str:
    s = re.sub(r"[^A-Za-z0-9_]", "_", name)
    return f"u_{s}" if s and s[0].isdigit() else s


def default_shermes() -> str:
    sdk = os.environ.get("HERMES_VITA_SDK", "/opt/hermes-vita")
    for cand in [
        f"{sdk}/bin/shermes",
        "build/hermes_macos/bin/shermes",
    ]:
        if Path(cand).is_file():
            return cand
    return "build/hermes_macos/bin/shermes"


def bundle_shim(shim_dir: Path, out_file: Path) -> None:
    parts = sorted(shim_dir.glob("[0-9]*.js"))
    if not parts:
        raise FileNotFoundError(f"No shim modules found in {shim_dir}")
    chunks = ["(function(global) {\n    'use strict';\n"]
    for p in parts:
        chunks.append(f"\n// === {p.name} ===\n")
        chunks.append(p.read_text(encoding="utf-8"))
    chunks.append("\n})(globalThis);\n")
    out_file.write_text("".join(chunks), encoding="utf-8")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", default="data/game/www")
    ap.add_argument("--shim-dir", default="src/shim")
    ap.add_argument("--shermes", default=default_shermes())
    ap.add_argument("--out-dir", default="build/aot_js")
    args = ap.parse_args()

    game_dir = Path(args.game_dir)
    shim_dir = Path(args.shim_dir)
    shermes = Path(args.shermes)
    out_dir = Path(args.out_dir)
    tmp_dir = out_dir / "_patched_js"
    out_dir.mkdir(parents=True, exist_ok=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)

    if not shermes.is_file():
        print(f"ERROR: shermes not found at {shermes}", file=sys.stderr)
        return 1

    # Remove stale generated .c units before regenerating
    for old_c in out_dir.glob("fh_*.c"):
        old_c.unlink()

    # 1. Bundle src/shim/0*.js -> bootstrap.js (AOT unit #0!)
    bootstrap_js = tmp_dir / "bootstrap.js"
    bundle_shim(shim_dir, bootstrap_js)
    modules = [("bootstrap.js", bootstrap_js)]

    # 2. Core MV scripts + enabled plugins from plugins.js
    scripts = list(CORE_SCRIPTS)
    plugs_text = (game_dir / "js/plugins.js").read_text(encoding="utf-8")
    plugs_json = plugs_text[plugs_text.find("[") : plugs_text.rfind("]") + 1]
    for p in json.loads(plugs_json):
        name = p.get("name", "")
        if p.get("status") and name and name not in DISABLED_PLUGINS:
            rel = f"js/plugins/{name}.js"
            if (game_dir / rel).is_file():
                scripts.append(rel)

    for rel in scripts:
        src_path = game_dir / rel
        if rel == "js/rpg_objects.js" or rel in PLUGIN_EVAL_PATCHES:
            patched = apply_patches(rel, src_path.read_text(encoding="utf-8-sig", errors="replace"))
            patched_path = tmp_dir / src_path.name
            patched_path.write_text(patched, encoding="utf-8")
            modules.append((rel, patched_path))
        else:
            modules.append((rel, src_path))

    print(f"Compiling {len(modules)} JS modules with {shermes}...")

    units = []  # (rel_path, unit_name, c_filename)
    for idx, (rel, compile_src) in enumerate(modules):
        unit_name = f"fh_{idx:02d}_{sanitize_ident(Path(rel).stem)}"
        c_name = f"{unit_name}.c"
        c_path = out_dir / c_name

        cmd = [
            str(shermes),
            "-O",
            "-g0",
            "-w",
            "-emit-c",
            f"-exported-unit={unit_name}",
            "-o",
            str(c_path),
            str(compile_src),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(f"FAILED compiling {rel}:\n{res.stderr}", file=sys.stderr)
            return 1
        units.append((rel, unit_name, c_name))

    # Generate aot_registry.c
    reg_lines = [
        '#include "hermes/VM/static_h.h"',
        "#include <string.h>",
        "",
    ]
    for _, unit_name, _ in units:
        reg_lines.append(f"extern SHUnit *sh_export_{unit_name}(void);")
    reg_lines += [
        "",
        "typedef struct {",
        "    const char *path;",
        "    SHUnit *(*creator)(void);",
        "} FhAotEntry;",
        "",
        "static const FhAotEntry kAotEntries[] = {",
    ]
    for rel, unit_name, _ in units:
        reg_lines.append(f'    {{"{rel}", sh_export_{unit_name}}},')
    reg_lines += [
        "    {NULL, NULL}",
        "};",
        "",
        "SHUnit *(*fh_find_aot_unit(const char *rel_path))(void) {",
        "    if (!rel_path) return NULL;",
        "    for (size_t i = 0; kAotEntries[i].path != NULL; ++i) {",
        "        if (strcmp(kAotEntries[i].path, rel_path) == 0) {",
        "            return kAotEntries[i].creator;",
        "        }",
        "    }",
        "    return NULL;",
        "}",
        "",
    ]
    (out_dir / "aot_registry.c").write_text("\n".join(reg_lines), encoding="utf-8")

    # Generate aot_sources.cmake
    cmake_lines = ["set(AOT_JS_SOURCES", '    "${CMAKE_CURRENT_LIST_DIR}/aot_registry.c"']
    for _, _, c_name in units:
        cmake_lines.append(f'    "${{CMAKE_CURRENT_LIST_DIR}}/{c_name}"')
    cmake_lines.append(")")
    (out_dir / "aot_sources.cmake").write_text("\n".join(cmake_lines) + "\n", encoding="utf-8")

    print(f"Done! Generated {len(units)} AOT C units + aot_registry.c in {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
