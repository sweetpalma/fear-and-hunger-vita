#!/usr/bin/env python3
"""Compile Fear & Hunger's shim + RPG Maker MV JS (core + enabled plugins)
ahead-of-time into C source files via Static Hermes (shermes).

Outputs into <out_dir>:
  - mv_*.c             (shermes-compiled C for bootstrap + each JS module)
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


def read_config_names(shim_dir: Path) -> set:
    """Collect the MV.config keys declared in registry.js.

    Used to reject a misspelled --config/--flag at build time instead of silently
    setting a property no patch ever reads.
    """
    text = (shim_dir / "registry.js").read_text(encoding="utf-8")
    match = re.search(r"MV\.config\s*=\s*\{(.*?)\n[ \t]*\};", text, re.S)
    if not match:
        raise ValueError("Could not find the MV.config block in registry.js")
    return set(re.findall(r"^[ \t]+([A-Za-z_]\w*)\s*:", match.group(1), re.M))


def parse_flag_overrides(shim_dir: Path, debug: bool, flag_args) -> dict:
    """Build the {key: value} map to inject into MV.config, validated against registry.js."""
    known = read_config_names(shim_dir)
    overrides = {}

    if debug:
        # --debug is just a preset over the two diagnostics keys; debug.js reads
        # 'profile' to decide whether to install its profilers at all, and
        # 'deepEventProfile' to add per-event timing inside MapProf/EvProf.
        overrides["profile"] = True
        overrides["deepEventProfile"] = True

    for item in flag_args:
        if "=" not in item:
            raise ValueError(f"--config expects KEY=VALUE, got {item!r}")
        key, _, raw = item.partition("=")
        key = key.strip()
        if key not in known:
            raise ValueError(
                f"unknown config key {key!r}; registry.js declares: {', '.join(sorted(known))}"
            )
        try:
            overrides[key] = json.loads(raw)
        except json.JSONDecodeError:
            raise ValueError(
                f"value for {key} must be JSON (true, 30, [88], \"Scene_Map\"), got {raw!r}"
            ) from None

    return overrides


def bundle_shim(shim_dir: Path, out_file: Path, exclude_tags=(), flag_overrides=None) -> None:
    """Concatenate the shim modules listed in manifest.json into one IIFE.

    Load order is the manifest order (registry.js first, debug.js last).
    Fails if a listed module is missing or if a .js file on disk is not listed,
    so a new module can never be silently left out of the bundle.
    """
    manifest_path = shim_dir / "manifest.json"
    if not manifest_path.is_file():
        raise FileNotFoundError(f"No shim manifest at {manifest_path}")
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    entries = manifest.get("modules") or []
    if not entries:
        raise ValueError(f"{manifest_path} lists no modules")

    exclude = set(exclude_tags)
    listed, selected, dropped = set(), [], []
    for entry in entries:
        rel = entry["file"]
        path = shim_dir / rel
        if not path.is_file():
            raise FileNotFoundError(f"{manifest_path} lists missing module {rel}")
        listed.add(rel)
        tags = set(entry.get("tags", ()))
        if tags & exclude:
            dropped.append(rel)
        else:
            selected.append((rel, path))

    unlisted = sorted(
        str(p.relative_to(shim_dir)) for p in shim_dir.rglob("*.js") if str(p.relative_to(shim_dir)) not in listed
    )
    if unlisted:
        raise ValueError(f"shim modules not listed in {manifest_path}: {', '.join(unlisted)}")

    chunks = ["(function(global) {\n    'use strict';\n"]
    for rel, path in selected:
        chunks.append(f"\n// === {rel} ===\n")
        chunks.append(path.read_text(encoding="utf-8"))

    # Flag overrides go last, after every module has been concatenated. MV is a
    # plain var in registry.js, so it is in scope here, and nothing has called
    # MV.run() yet -- the phases are driven later from C++ via __patchRpgCore
    # and __triggerOnload, so the patches still see the overridden values.
    if flag_overrides:
        chunks.append("\n// === build-time config overrides (tools/js_compile.py) ===\n")
        summary = []
        for key in sorted(flag_overrides):
            literal = json.dumps(flag_overrides[key])
            chunks.append(f"    MV.config.{key} = {literal};\n")
            summary.append(f"{key}={literal}")
        # Surfaced in debug.log so a profiling build is never mistaken for a
        # release one when reading a log after the fact.
        banner = json.dumps("[Build] MV.config overridden: " + " ".join(summary))
        chunks.append(f"    console.log({banner});\n")

    chunks.append("\n})(globalThis);\n")
    out_file.write_text("".join(chunks), encoding="utf-8")

    note = f" (excluded: {', '.join(dropped)})" if dropped else ""
    print(f"Bundled {len(selected)} shim modules: {', '.join(r for r, _ in selected)}{note}")
    if flag_overrides:
        print("Flag overrides: " + " ".join(f"{k}={json.dumps(v)}" for k, v in sorted(flag_overrides.items())))


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--game-dir", default="data/game/www")
    ap.add_argument("--shim-dir", default="src/shim")
    ap.add_argument("--shermes", default=default_shermes())
    ap.add_argument("--out-dir", default="build/aot")
    ap.add_argument(
        "--exclude-tag",
        action="append",
        default=[],
        metavar="TAG",
        help="skip shim modules carrying this manifest tag (e.g. --exclude-tag debug)",
    )
    ap.add_argument(
        "--debug",
        action="store_true",
        help="profiling build: sets MV.config.profile and MV.config.deepEventProfile",
    )
    ap.add_argument(
        "--config",
        "--flag",
        dest="flag",
        action="append",
        default=[],
        metavar="KEY=VALUE",
        help="override one MV.config key from registry.js, value as JSON (repeatable)",
    )
    args = ap.parse_args()

    game_dir = Path(args.game_dir)
    shim_dir = Path(args.shim_dir)
    shermes = Path(args.shermes)
    out_dir = Path(args.out_dir)
    tmp_dir = out_dir / "_patched_js"
    out_dir.mkdir(parents=True, exist_ok=True)
    tmp_dir.mkdir(parents=True, exist_ok=True)

    # Validated before the toolchain lookup so a mistyped --flag reports straight
    # away instead of after a missing-shermes error.
    try:
        overrides = parse_flag_overrides(shim_dir, args.debug, args.flag)
    except ValueError as e:
        print(f"ERROR: {e}", file=sys.stderr)
        return 1

    # debug.js is where the profilers live, so asking for them while excluding
    # the module that provides them cannot do anything useful.
    if overrides.get("profile") and "debug" in set(args.exclude_tag):
        print(
            "ERROR: --debug needs the debug shim module, but --exclude-tag debug drops it",
            file=sys.stderr,
        )
        return 1

    if not shermes.is_file():
        print(f"ERROR: shermes not found at {shermes}", file=sys.stderr)
        return 1

    # 1. Bundle the shim modules from manifest.json -> bootstrap.js (AOT unit #0!)
    bootstrap_js = tmp_dir / "bootstrap.js"
    bundle_shim(shim_dir, bootstrap_js, exclude_tags=args.exclude_tag, flag_overrides=overrides)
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

    patched_total = 0
    patched_files = 0
    for rel in scripts:
        src_path = game_dir / rel
        if rel == "js/rpg_objects.js" or rel in PLUGIN_EVAL_PATCHES:
            patched, applied = apply_patches(rel, src_path.read_text(encoding="utf-8-sig", errors="replace"))
            patched_total += applied
            patched_files += 1
            patched_path = tmp_dir / src_path.name
            patched_path.write_text(patched, encoding="utf-8")
            modules.append((rel, patched_path))
        else:
            modules.append((rel, src_path))
    print(f"Rewrote {patched_total} lexical eval() sites across {patched_files} files")

    print(f"Compiling {len(modules)} JS modules with {shermes}...")

    # Compile each module to a temp file and only replace <out_dir>/<c_name> if changed
    # (preserves mtimes so incremental CMake builds only recompile modified JS units!)
    generated_names = set()
    units = []  # (rel_path, unit_name, c_filename)
    changed_count = 0
    for idx, (rel, compile_src) in enumerate(modules):
        unit_name = f"mv_{idx:02d}_{sanitize_ident(Path(rel).stem)}"
        c_name = f"{unit_name}.c"
        c_path = out_dir / c_name
        tmp_c_path = tmp_dir / c_name
        generated_names.add(c_name)

        cmd = [
            str(shermes),
            "-O",
            "-g0",
            "-w",
            "-emit-c",
            f"-exported-unit={unit_name}",
            "-o",
            str(tmp_c_path),
            str(compile_src),
        ]
        res = subprocess.run(cmd, capture_output=True, text=True)
        if res.returncode != 0:
            print(f"FAILED compiling {rel}:\n{res.stderr}", file=sys.stderr)
            return 1
        new_bytes = tmp_c_path.read_bytes()
        if not c_path.is_file() or c_path.read_bytes() != new_bytes:
            c_path.write_bytes(new_bytes)
            changed_count += 1
        units.append((rel, unit_name, c_name))

    # Remove stale mv_*.c (and legacy fh_*.c) files that are no longer in the unit list
    for pattern in ("mv_*.c", "fh_*.c"):
        for old_c in out_dir.glob(pattern):
            if old_c.name not in generated_names:
                old_c.unlink()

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
        "} MvAotEntry;",
        "",
        "static const MvAotEntry kAotEntries[] = {",
    ]
    for rel, unit_name, _ in units:
        reg_lines.append(f'    {{"{rel}", sh_export_{unit_name}}},')
    reg_lines += [
        "    {NULL, NULL}",
        "};",
        "",
        "SHUnit *(*mv_find_aot_unit(const char *rel_path))(void) {",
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
    reg_text = "\n".join(reg_lines)
    reg_path = out_dir / "aot_registry.c"
    if not reg_path.is_file() or reg_path.read_text(encoding="utf-8") != reg_text:
        reg_path.write_text(reg_text, encoding="utf-8")

    # Generate aot_sources.cmake
    cmake_lines = ["set(AOT_JS_SOURCES", '    "${CMAKE_CURRENT_LIST_DIR}/aot_registry.c"']
    for _, _, c_name in units:
        cmake_lines.append(f'    "${{CMAKE_CURRENT_LIST_DIR}}/{c_name}"')
    cmake_lines.append(")")
    cmake_text = "\n".join(cmake_lines) + "\n"
    cmake_path = out_dir / "aot_sources.cmake"
    if not cmake_path.is_file() or cmake_path.read_text(encoding="utf-8") != cmake_text:
        cmake_path.write_text(cmake_text, encoding="utf-8")

    print(f"Done! {len(units)} AOT C units ({changed_count} updated) in {out_dir}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
