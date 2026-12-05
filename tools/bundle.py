#!/usr/bin/env python3
"""
Prepare Fear & Hunger (RPG Maker MV) assets for the QuickJS / PS Vita runtime.

Reads from `data/game/www` (read-only) and writes a clean, decrypted bundle to
`build/gamedata` (or a custom output directory):
  - Decrypts .rpgmvp -> .png and .rpgmvo -> .ogg using System.json's encryptionKey
  - Updates System.json (hasEncryptedImages = false, hasEncryptedAudio = false)
  - Disables desktop-only Steamworks plugin (Archeia_Steamworks) in plugins.js
  - Strips junk/non-runtime files (.DS_Store, __MACOSX, .psd, .xmp, .node, js_copies)
"""

import argparse
from concurrent.futures import ThreadPoolExecutor
import hashlib
import json
import os
import shutil
import struct
import subprocess
import sys
from pathlib import Path

try:
    from PIL import Image as PILImage
    import lz4.block as lz4_block
    import numpy as np
    HAS_MVTEX = True
except ImportError:
    HAS_MVTEX = False

SKIP_DIRS = {"__MACOSX", "js_copies", "save"}
SKIP_EXTS = {".psd", ".xmp", ".node"}
SKIP_NAMES = {".DS_Store", "Thumbs.db", "greenworks.js"}

# Files kept in build/data/ (for tools/js_compile.py & desktop debugging) but omitted from game.pak
# because JS (except js/plugins.js) is AOT-compiled into eboot.bin and video playback is stubbed.
PAK_SKIP_TOP_DIRS = {"movies"}
PAK_KEEP_JS_FILES = {"js/plugins.js"}
PAK_SKIP_EXTS = {".txt"}
PAK_SKIP_NAMES = {"index.html", "package.json", "gamefont.css", ".ogg_opt_v1"}

# All runtime image folders pre-decoded to LZ4-compressed 16-bit/half-res MVT2 (.mvtex)
# for ~30x faster Vita loading and 2x-8x lower RAM/VRAM!
MVTEX_FOLDERS = {
    "tilesets", "characters", "pictures", "enemies",
    "battlebacks1", "battlebacks2", "system",
    "titles1", "titles2", "faces", "parallaxes",
    "animations", "sv_actors",
}

RPGMV_HEADER_LEN = 16

# SHA-256 of the small, version-identifying files in a www/ tree. Checked before anything is
# read out of the source copy, so an unsupported release fails here instead of on hardware.
KNOWN_RELEASES = {
    "Fear & Hunger v1.4.1": {
        "data/System.json":   "0f874757e2a976c628b3a8c8d42132503ece94b71a3fc67d70ecb2b57c066fb8",
        "data/MapInfos.json": "07b59fa36d24836bf040e5dc157f8c3ee161b9e177eece96a8f44d78fa66fa1d",
        "data/Actors.json":   "404fd5dc519a860a4587805fa2b151f4a7d03105a5ca7d762d051a7ada56fef1",
        "js/plugins.js":      "08393b363559e1b8ce32e634c8a02e5978f3fa7901f48848b2bd86f446da1905",
        "js/rpg_core.js":     "46c3fd988480bf4644fa2c69dfd1bfe7ac09a9c6dc9583cffa834d9b56f2f65b",
        "js/rpg_objects.js":  "0d34d6d0a9a51b7bc598cddff1ed766cf669b68934b2ef4a511884888ad6bc9c",
        "js/rpg_managers.js": "a8e44210dcbd98b967967b2d2248d36123a49b6c79a40c39947497650d27981b",
    },
}


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(1 << 20), b""):
            h.update(chunk)
    return h.hexdigest()


def verify_game_version(src_root: Path):
    """Returns (label, []) on an exact match, else (None, lines) describing the closest release."""
    closest_label, closest_diff, closest_lines = None, None, []

    for label, expected in KNOWN_RELEASES.items():
        actual = {}
        for rel in expected:
            path = src_root / rel
            actual[rel] = sha256_file(path) if path.is_file() else None

        diff = [rel for rel, want in expected.items() if actual[rel] != want]
        if not diff:
            return label, []

        if closest_diff is None or len(diff) < len(closest_diff):
            closest_label, closest_diff = label, diff
            closest_lines = [
                f"    {rel}: {'missing' if actual[rel] is None else actual[rel][:16] + '...'}"
                f" (expected {expected[rel][:16]}...)"
                for rel in diff
            ]

    summary = (
        f"  Closest match is {closest_label} "
        f"({len(closest_diff)} of {len(KNOWN_RELEASES[closest_label])} checked files differ):"
    )
    return None, [summary, *closest_lines]


def decrypt_rpgmv_bytes(raw: bytes, key_bytes: bytes) -> bytes:
    if len(raw) < RPGMV_HEADER_LEN * 2:
        raise ValueError(f"Encrypted file too short ({len(raw)} bytes)")
    # Strip the 16-byte fake RPGMV header, then XOR the first 16 payload bytes
    body = bytearray(raw[RPGMV_HEADER_LEN:])
    for i in range(RPGMV_HEADER_LEN):
        body[i] ^= key_bytes[i]
    return bytes(body)


def patch_plugins_js(src_path: Path, dst_path: Path) -> None:
    text = src_path.read_text(encoding="utf-8")
    start = text.index("[")
    end = text.rindex("]") + 1
    plugins = json.loads(text[start:end])

    disabled = []
    for p in plugins:
        if p.get("name") in ("Archeia_Steamworks", "OrangeGreenworks", "physical_attack_animation") and p.get("status"):
            p["status"] = False
            disabled.append(p["name"])

    patched = text[:start] + json.dumps(plugins, ensure_ascii=False, separators=(",", ":")) + text[end:]
    dst_path.write_text(patched, encoding="utf-8")
    print(f"  Patched plugins.js (disabled desktop plugins: {', '.join(disabled) or 'none'})")


def split_large_databases(dst_root: Path) -> None:
    """Split huge Troops.json (12.5MB) and CommonEvents.json (5.7MB) for on-demand loading on PS Vita."""
    data_dir = dst_root / "data"

    troops_path = data_dir / "Troops.json"
    if troops_path.is_file():
        troops = json.loads(troops_path.read_text(encoding="utf-8"))
        troops_dir = data_dir / "troops"
        troops_dir.mkdir(exist_ok=True)
        for idx, item in enumerate(troops):
            if item is not None:
                (troops_dir / f"{idx}.json").write_text(
                    json.dumps(item, ensure_ascii=False, separators=(",", ":")),
                    encoding="utf-8",
                )
        (data_dir / "Troops_meta.json").write_text(
            json.dumps({"length": len(troops)}, separators=(",", ":")),
            encoding="utf-8",
        )
        troops_path.unlink()
        print(f"  Split Troops.json -> {len(troops)} lazy troop files")

    ce_path = data_dir / "CommonEvents.json"
    if ce_path.is_file():
        ces = json.loads(ce_path.read_text(encoding="utf-8"))
        ce_dir = data_dir / "common_events"
        ce_dir.mkdir(exist_ok=True)
        meta = []
        for idx, item in enumerate(ces):
            if item is None:
                meta.append(None)
            else:
                (ce_dir / f"{idx}.json").write_text(
                    json.dumps(item.get("list", []), ensure_ascii=False, separators=(",", ":")),
                    encoding="utf-8",
                )
                meta.append({
                    "id": item.get("id", idx),
                    "name": item.get("name", ""),
                    "switchId": item.get("switchId", 1),
                    "trigger": item.get("trigger", 0),
                })
        (data_dir / "CommonEvents_meta.json").write_text(
            json.dumps(meta, ensure_ascii=False, separators=(",", ":")),
            encoding="utf-8",
        )
        ce_path.unlink()
        print(f"  Split CommonEvents.json -> {len(ces)} lazy common event files")

    # Also split large event command lists out of MapXXX.json files (>200 KB) so map transitions
    # on Vita parse in ~10-25ms instead of 350ms and use 75% less JS heap.
    scripts_root = data_dir / "map_scripts"
    split_maps = 0
    split_events = 0
    for map_path in sorted(data_dir.glob("Map[0-9][0-9][0-9].json")):
        if map_path.stat().st_size < 200 * 1024:
            continue
        map_obj = json.loads(map_path.read_text(encoding="utf-8"))
        events = map_obj.get("events")
        if not events:
            continue
        map_tag = map_path.stem
        map_script_dir = scripts_root / map_tag
        map_script_dir.mkdir(parents=True, exist_ok=True)
        changed = False
        for ev in events:
            if not ev or not ev.get("pages"):
                continue
            pages = ev["pages"]
            total_cmds = sum(len(pg.get("list") or []) for pg in pages if pg)
            if total_cmds <= 12:
                continue
            ev_id = ev.get("id", 0)
            page_lists = []
            for pg in pages:
                page_lists.append(pg.get("list") or [])
                pg["list"] = None
            ev["_lazy"] = True
            (map_script_dir / f"{ev_id}.json").write_text(
                json.dumps(page_lists, ensure_ascii=False, separators=(",", ":")),
                encoding="utf-8",
            )
            split_events += 1
            changed = True
        if changed:
            map_path.write_text(
                json.dumps(map_obj, ensure_ascii=False, separators=(",", ":")),
                encoding="utf-8",
            )
            split_maps += 1
    if split_maps:
        print(f"  Split {split_events} event scripts across {split_maps} large MapXXX.json files")


def convert_hot_pngs_to_mvtex(dst_root: Path, force: bool = False) -> None:
    """Pre-decode PNG folders into LZ4-compressed 16-bit/half-res MVT2 (.mvtex) for Vita."""
    if not HAS_MVTEX:
        print("  Skipping .mvtex pre-decoding (install 'pillow', 'lz4', and 'numpy' to enable)")
        return

    img_root = dst_root / "img"
    if not img_root.is_dir():
        return

    jobs = []
    for folder in sorted(MVTEX_FOLDERS):
        sub = img_root / folder
        if not sub.is_dir():
            continue
        for png_path in sorted(sub.rglob("*.png")):
            mvtex_path = png_path.with_suffix(".mvtex")
            if force or not mvtex_path.exists():
                jobs.append((folder, png_path, mvtex_path))

    if not jobs:
        print("  All hot .mvtex textures already up to date")
        return

    def _encode_one(item):
        folder, png_path, mvtex_path = item
        with PILImage.open(png_path) as im:
            rgba_im = im.convert("RGBA")
            orig_w, orig_h = rgba_im.size
            # Half-res giant sv_actors / pictures / enemies sheets (> 1024 px) for 4x smaller textures
            half_res = folder in ("sv_actors", "pictures", "enemies") and (orig_w > 1024 or orig_h > 1024)
            if half_res:
                phys_w = max(1, orig_w // 2)
                phys_h = max(1, orig_h // 2)
                rgba_im = rgba_im.resize((phys_w, phys_h), PILImage.Resampling.BILINEAR)
            arr = np.asarray(rgba_im, dtype=np.uint16)

        # Keep img/system (Window.png etc.) as 32-bit RGBA8888 for crisp UI gradients
        if folder == "system":
            raw = arr.astype(np.uint8).tobytes()
            comp = lz4_block.compress(raw, mode="high_compression", compression=9, store_size=False)
            header = struct.pack("<4sIII", b"MVTX", orig_w, orig_h, len(comp))
        else:
            r = arr[:, :, 0]
            g = arr[:, :, 1]
            b = arr[:, :, 2]
            a = arr[:, :, 3]
            if int(a.min()) == 255:
                # Opaque -> 16-bit RGB565 (fmt=1)
                px16 = ((r >> 3) << 11) | ((g >> 2) << 5) | (b >> 3)
                fmt_flags = 1
            else:
                # Transparent -> 16-bit RGBA4444 (fmt=2)
                px16 = ((r >> 4) << 12) | ((g >> 4) << 8) | ((b >> 4) << 4) | (a >> 4)
                fmt_flags = 2
            if half_res:
                fmt_flags |= 0x100
            phys_w, phys_h = rgba_im.size
            raw = px16.astype("<u2").tobytes()
            comp = lz4_block.compress(raw, mode="high_compression", compression=9, store_size=False)
            header = struct.pack("<4sIIII", b"MVT2", phys_w, phys_h, fmt_flags, len(comp))

        mvtex_path.write_bytes(header + comp)
        return png_path.stat().st_size, len(header) + len(comp)

    png_total = 0
    mvtex_total = 0
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for p_sz, f_sz in ex.map(_encode_one, jobs):
            png_total += p_sz
            mvtex_total += f_sz

    print(
        f"  Pre-decoded {len(jobs)} hot PNGs -> .mvtex (LZ4): "
        f"{png_total / (1024*1024):.1f} MB PNG -> {mvtex_total / (1024*1024):.1f} MB .mvtex"
    )


FFMPEG_MISSING_MSG = """\
ERROR: 'ffmpeg' was not found on PATH, and it is required to prepare the audio.

The game ships ~200 MB of OGG audio at sample rates from 11 kHz to 96 kHz, in mono,
stereo, and one 6-channel file. The transcode pass resamples all of it to the 44.1 kHz
stereo rate the Vita mixer runs at, and shrinks it to ~53 MB (game.pak: ~178 MB rather
than ~325 MB). Skipping it costs both space and runtime CPU on every sound played.

Install ffmpeg:
  Windows   winget install Gyan.FFmpeg
  macOS     brew install ffmpeg
  Debian    sudo apt install ffmpeg

Or use the Docker path, which includes it:
  docker compose run --rm bundle

To build without the audio pass anyway, re-run with --no-ogg-opt."""

NO_OGG_OPT_WARNING = """\
WARNING: --no-ogg-opt given; audio will be packed as-is.
  game.pak will be roughly 325 MB instead of ~178 MB, and the Vita mixer will resample
  nearly every sound at playback time (sources range from 11 kHz to 96 kHz)."""


def optimize_ogg_audio(dst_root: Path, force: bool = False) -> None:
    """Transcode OGG audio to 44.1 kHz Vorbis (~112 kbps BGM/BGS/ME, ~96 kbps SE) for Vita."""
    ffmpeg = shutil.which("ffmpeg")
    if not ffmpeg:
        print(FFMPEG_MISSING_MSG, file=sys.stderr)
        raise SystemExit(1)

    audio_root = dst_root / "audio"
    if not audio_root.is_dir():
        return

    stamp = audio_root / ".ogg_opt_v1"
    if not force and stamp.exists():
        print("  OGG audio already optimized (use --force to re-encode)")
        return

    oggs = sorted(audio_root.rglob("*.ogg"))
    if not oggs:
        return

    # Group identical files by SHA-256 so duplicates (e.g. bgm/bgs/me copies) are only encoded once
    by_hash = {}
    for p in oggs:
        h = hashlib.sha256(p.read_bytes()).digest()
        rel = p.relative_to(audio_root).as_posix()
        q = "2" if rel.startswith("se/") else "3"
        by_hash.setdefault((h, q), []).append(p)

    def _transcode_group(item):
        (_h, q), paths = item
        src = paths[0]
        orig_bytes = src.read_bytes()
        tmp = src.with_suffix(".ogg.tmp")
        try:
            res = subprocess.run(
                [
                    ffmpeg, "-y", "-v", "error",
                    "-i", str(src),
                    "-vn", "-map_metadata", "-1",
                    "-ar", "44100",
                    "-c:a", "libvorbis", "-q:a", q,
                    "-f", "ogg",
                    str(tmp),
                ],
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
            )
            if res.returncode == 0 and tmp.is_file():
                new_bytes = tmp.read_bytes()
                if new_bytes.startswith(b"OggS") and len(new_bytes) < len(orig_bytes):
                    for p in paths:
                        p.write_bytes(new_bytes)
                    return len(orig_bytes) * len(paths), len(new_bytes) * len(paths)
        finally:
            if tmp.exists():
                tmp.unlink()
        return len(orig_bytes) * len(paths), len(orig_bytes) * len(paths)

    orig_total = 0
    opt_total = 0
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for o_sz, n_sz in ex.map(_transcode_group, list(by_hash.items())):
            orig_total += o_sz
            opt_total += n_sz

    stamp.write_text("v1\n", encoding="utf-8")
    print(
        f"  Optimized {len(oggs)} OGG files ({len(by_hash)} unique) -> 44.1 kHz Vorbis: "
        f"{orig_total / (1024*1024):.1f} MB -> {opt_total / (1024*1024):.1f} MB"
    )


def pack_directory(src_dir: Path, pak_path: Path, compress_json: bool = True) -> None:
    """Pack runtime files under src_dir into a deduplicated MVPAK001 archive (with MVZ4 LZ4 JSON)."""
    pak_path.parent.mkdir(parents=True, exist_ok=True)
    entries = []
    skipped_replaced_pngs = 0
    skipped_unused = 0
    for root, dirs, files in os.walk(src_dir):
        rel_dir = Path(root).relative_to(src_dir)
        if rel_dir == Path("."):
            dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS and d not in PAK_SKIP_TOP_DIRS)
        else:
            dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        file_set = set(files)
        for name in sorted(files):
            if name in SKIP_NAMES or name in PAK_SKIP_NAMES or Path(name).suffix.lower() in PAK_SKIP_EXTS:
                skipped_unused += 1
                continue
            # If a pre-decoded .mvtex exists alongside a .png, only pack the .mvtex into game.pak
            if name.lower().endswith(".png") and (name[:-4] + ".mvtex") in file_set:
                skipped_replaced_pngs += 1
                continue
            full = Path(root) / name
            rel = full.relative_to(src_dir).as_posix()
            if rel.startswith("js/") and rel not in PAK_KEEP_JS_FILES:
                skipped_unused += 1
                continue
            entries.append((rel, full))

    # Pre-compress unique .json blobs in parallel (MVZ4 magic + u32 raw_size + LZ4-HC block)
    use_lz4 = compress_json and HAS_MVTEX
    json_cache = {}
    json_raw_total = 0
    json_comp_total = 0
    if use_lz4:
        unique_jsons = {}
        for rel, full in entries:
            if not rel.lower().endswith(".json"):
                continue
            raw = full.read_bytes()
            h = hashlib.sha256(raw).digest()
            if h not in unique_jsons:
                unique_jsons[h] = raw

        def _compress_json(item):
            h, raw = item
            if len(raw) < 32:
                return h, raw, len(raw), len(raw)
            comp = lz4_block.compress(raw, mode="high_compression", compression=9, store_size=False)
            if 8 + len(comp) < len(raw):
                payload = struct.pack("<4sI", b"MVZ4", len(raw)) + comp
                return h, payload, len(raw), len(payload)
            return h, raw, len(raw), len(raw)

        with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
            for h, payload, rsz, csz in ex.map(_compress_json, list(unique_jsons.items())):
                json_cache[h] = payload
                json_raw_total += rsz
                json_comp_total += csz

    written_blobs = {}
    dedup_count = 0
    dedup_bytes = 0

    with open(pak_path, "wb") as out:
        # Reserve 24-byte header: magic(8) + count(u32) + reserved(u32) + toc_offset(u64)
        out.write(b"\x00" * 24)
        toc = []
        for rel, full in entries:
            raw = full.read_bytes()
            h = hashlib.sha256(raw).digest()
            data = json_cache.get(h, raw) if use_lz4 and rel.lower().endswith(".json") else raw
            blob_key = (h, data is not raw)
            prev = written_blobs.get(blob_key)
            if prev is not None:
                offset, size = prev
                dedup_count += 1
                dedup_bytes += len(data)
            else:
                offset = out.tell()
                out.write(data)
                size = len(data)
                written_blobs[blob_key] = (offset, size)
            toc.append((rel.encode("utf-8"), offset, size))

        toc_offset = out.tell()
        for rel_b, offset, size in toc:
            out.write(struct.pack("<H", len(rel_b)))
            out.write(rel_b)
            out.write(struct.pack("<QQ", offset, size))

        out.seek(0)
        out.write(b"MVPAK001")
        out.write(struct.pack("<IIQ", len(toc), 0, toc_offset))

    pak_mb = pak_path.stat().st_size / (1024 * 1024)
    print(f"  Packed {len(entries)} files into single archive: {pak_path} ({pak_mb:.1f} MB)")
    if dedup_count:
        print(f"    Deduplicated {dedup_count} identical entries ({dedup_bytes / (1024*1024):.1f} MB saved)")
    if use_lz4 and json_raw_total > 0:
        print(
            f"    LZ4-compressed unique JSON: "
            f"{json_raw_total / (1024*1024):.1f} MB -> {json_comp_total / (1024*1024):.1f} MB"
        )


def main() -> int:
    parser = argparse.ArgumentParser(description="Prepare Fear & Hunger assets for QuickJS/Vita")
    parser.add_argument("--src", default="data/game/www", help="Source RPG Maker MV www directory")
    parser.add_argument("--dst", default="build/data", help="Output directory")
    parser.add_argument("--pack", default="", help="Also pack into a single-file MVPAK archive (e.g. build/game.pak)")
    parser.add_argument("--no-mvtex", action="store_true", help="Skip pre-decoding hot PNGs to LZ4 .mvtex")
    parser.add_argument(
        "--no-ogg-opt",
        action="store_true",
        help="Skip transcoding OGG audio to 44.1 kHz Vorbis (needs no ffmpeg, but roughly doubles game.pak)",
    )
    parser.add_argument("--no-json-lz4", action="store_true", help="Skip LZ4-compressing JSON entries in game.pak")
    parser.add_argument("--force", action="store_true", help="Overwrite existing output files")
    parser.add_argument(
        "--skip-version-check",
        action="store_true",
        help="Convert the source copy even if it is not a known Fear & Hunger release",
    )
    args = parser.parse_args()

    src_root = Path(args.src).resolve()
    dst_root = Path(args.dst).resolve()

    if not (src_root / "data" / "System.json").is_file():
        print(
            f"ERROR: Fear & Hunger game files not found ({src_root / 'data' / 'System.json'}).\n"
            "To prepare the game files:\n"
            "  1. Obtain a legal copy of Fear & Hunger (v1.4.1).\n"
            "  2. Unpack it into data/game/ so the 'www' directory sits at:\n"
            "       data/game/www/\n"
            "         ├── audio/\n"
            "         ├── data/System.json\n"
            "         ├── img/\n"
            "         └── js/\n"
            "     (On macOS .app builds, copy Game.app/Contents/Resources/app.nw/ to data/game/www/.)\n"
            "  3. Re-run: docker compose run --rm bundle",
            file=sys.stderr,
        )
        return 1

    version_label = "unverified (--skip-version-check)"
    if args.skip_version_check:
        print("WARNING: --skip-version-check given; source copy not checked against a known release.")
    else:
        version_label, report = verify_game_version(src_root)
        if version_label is None:
            print(
                "\n".join([
                    f"ERROR: {src_root} is not a Fear & Hunger release this port supports.",
                    *report,
                    "",
                    "Supported releases:",
                    *(f"  - {label}" for label in KNOWN_RELEASES),
                    "",
                    "The port's shims and AOT patches target those exact files, so another",
                    "version will most likely fail to build or crash on hardware. If you are",
                    "porting to a new version deliberately, re-run with --skip-version-check.",
                ]),
                file=sys.stderr,
            )
            return 1

    # Checked up front rather than after ~1 GB of copying, so a missing ffmpeg fails in seconds
    if args.no_ogg_opt:
        print(NO_OGG_OPT_WARNING)
    elif not shutil.which("ffmpeg"):
        print(FFMPEG_MISSING_MSG, file=sys.stderr)
        return 1

    with open(src_root / "data" / "System.json", "r", encoding="utf-8") as f:
        system_json = json.load(f)

    enc_key_hex = system_json.get("encryptionKey", "")
    key_bytes = bytes.fromhex(enc_key_hex) if enc_key_hex else b""
    if system_json.get("hasEncryptedImages") or system_json.get("hasEncryptedAudio"):
        if len(key_bytes) != 16:
            print("ERROR: System.json indicates encryption, but encryptionKey is invalid.", file=sys.stderr)
            return 1

    print(f"Preparing assets:\n  Source: {src_root}\n  Version: {version_label}\n  Output: {dst_root}")
    dst_root.mkdir(parents=True, exist_ok=True)
    (dst_root / "save").mkdir(exist_ok=True)

    stats = {
        "copied": 0,
        "decrypted_img": 0,
        "decrypted_aud": 0,
        "skipped": 0,
        "skipped_bytes": 0,
        "total_out_bytes": 0,
    }

    for root, dirs, files in os.walk(src_root):
        dirs[:] = [d for d in dirs if d not in SKIP_DIRS]
        rel_dir = Path(root).relative_to(src_root)
        out_dir = dst_root / rel_dir
        out_dir.mkdir(parents=True, exist_ok=True)

        for name in files:
            src_file = Path(root) / name
            ext = src_file.suffix.lower()

            if name in SKIP_NAMES or ext in SKIP_EXTS:
                stats["skipped"] += 1
                stats["skipped_bytes"] += src_file.stat().st_size
                continue

            if ext == ".rpgmvp":
                dst_file = out_dir / (src_file.stem + ".png")
                if args.force or not dst_file.exists():
                    dec = decrypt_rpgmv_bytes(src_file.read_bytes(), key_bytes)
                    if not dec.startswith(b"\x89PNG\r\n\x1a\n"):
                        print(f"  WARN: Decrypted {src_file.name} does not start with PNG magic!", file=sys.stderr)
                    dst_file.write_bytes(dec)
                stats["decrypted_img"] += 1
                stats["total_out_bytes"] += dst_file.stat().st_size
            elif ext == ".rpgmvo":
                dst_file = out_dir / (src_file.stem + ".ogg")
                if args.force or not dst_file.exists():
                    dec = decrypt_rpgmv_bytes(src_file.read_bytes(), key_bytes)
                    if not dec.startswith(b"OggS"):
                        print(f"  WARN: Decrypted {src_file.name} does not start with OggS magic!", file=sys.stderr)
                    dst_file.write_bytes(dec)
                stats["decrypted_aud"] += 1
                stats["total_out_bytes"] += dst_file.stat().st_size
            else:
                dst_file = out_dir / name
                if rel_dir == Path("data") and name == "System.json":
                    system_json["hasEncryptedImages"] = False
                    system_json["hasEncryptedAudio"] = False
                    dst_file.write_text(json.dumps(system_json, ensure_ascii=False), encoding="utf-8")
                elif rel_dir == Path("js") and name == "plugins.js":
                    patch_plugins_js(src_file, dst_file)
                else:
                    if args.force or not dst_file.exists():
                        shutil.copy2(src_file, dst_file)
                stats["copied"] += 1
                stats["total_out_bytes"] += dst_file.stat().st_size

    split_large_databases(dst_root)
    if not args.no_mvtex:
        convert_hot_pngs_to_mvtex(dst_root, force=args.force)
    if not args.no_ogg_opt:
        optimize_ogg_audio(dst_root, force=args.force)

    print(
        f"Done!\n"
        f"  Decrypted images (.rpgmvp -> .png): {stats['decrypted_img']}\n"
        f"  Decrypted audio  (.rpgmvo -> .ogg): {stats['decrypted_aud']}\n"
        f"  Copied other files:                 {stats['copied']}\n"
        f"  Skipped junk files:                 {stats['skipped']} "
        f"({stats['skipped_bytes'] / (1024*1024):.1f} MB saved)\n"
        f"  Output bundle size:                 {stats['total_out_bytes'] / (1024*1024):.1f} MB"
    )
    if args.pack:
        pack_directory(dst_root, Path(args.pack).resolve(), compress_json=not args.no_json_lz4)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
