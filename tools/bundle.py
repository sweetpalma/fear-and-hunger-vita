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
import json
import os
import shutil
import struct
import sys
from pathlib import Path

try:
    from PIL import Image as PILImage
    import lz4.block as lz4_block
    HAS_FHTEX = True
except ImportError:
    HAS_FHTEX = False

SKIP_DIRS = {"__MACOSX", "js_copies", "save"}
SKIP_EXTS = {".psd", ".xmp", ".node"}
SKIP_NAMES = {".DS_Store", "Thumbs.db", "greenworks.js"}

# Hot image folders pre-decoded to LZ4-compressed RGBA (.fhtex) for ~30x faster Vita loading
# (Excludes 220 MB sv_actors which Fear & Hunger barely uses, keeping game.pak compact.)
FHTEX_FOLDERS = {
    "tilesets", "characters", "pictures", "enemies",
    "battlebacks1", "battlebacks2", "system",
    "titles1", "titles2", "faces", "parallaxes",
}

RPGMV_HEADER_LEN = 16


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


def convert_hot_pngs_to_fhtex(dst_root: Path, force: bool = False) -> None:
    """Pre-decode hot PNG folders into LZ4-compressed RGBA (.fhtex) for ~30x faster Vita loading."""
    if not HAS_FHTEX:
        print("  Skipping .fhtex pre-decoding (install 'pillow' and 'lz4' to enable)")
        return

    img_root = dst_root / "img"
    if not img_root.is_dir():
        return

    jobs = []
    for folder in sorted(FHTEX_FOLDERS):
        sub = img_root / folder
        if not sub.is_dir():
            continue
        for png_path in sorted(sub.rglob("*.png")):
            fhtex_path = png_path.with_suffix(".fhtex")
            if force or not fhtex_path.exists():
                jobs.append((png_path, fhtex_path))

    if not jobs:
        print("  All hot .fhtex textures already up to date")
        return

    def _encode_one(pair):
        png_path, fhtex_path = pair
        with PILImage.open(png_path) as im:
            rgba_im = im.convert("RGBA")
            w, h = rgba_im.size
            raw = rgba_im.tobytes()
        comp = lz4_block.compress(raw, mode="high_compression", compression=9, store_size=False)
        header = struct.pack("<4sIII", b"FHTX", w, h, len(comp))
        fhtex_path.write_bytes(header + comp)
        return png_path.stat().st_size, len(header) + len(comp)

    png_total = 0
    fhtex_total = 0
    with ThreadPoolExecutor(max_workers=os.cpu_count() or 4) as ex:
        for p_sz, f_sz in ex.map(_encode_one, jobs):
            png_total += p_sz
            fhtex_total += f_sz

    print(
        f"  Pre-decoded {len(jobs)} hot PNGs -> .fhtex (LZ4): "
        f"{png_total / (1024*1024):.1f} MB PNG -> {fhtex_total / (1024*1024):.1f} MB .fhtex"
    )


def pack_directory(src_dir: Path, pak_path: Path) -> None:
    """Pack all files under src_dir into a single FHPAK001 archive (zero CPU overhead on Vita)."""
    pak_path.parent.mkdir(parents=True, exist_ok=True)
    entries = []
    skipped_replaced_pngs = 0
    for root, dirs, files in os.walk(src_dir):
        dirs[:] = sorted(d for d in dirs if d not in SKIP_DIRS)
        file_set = set(files)
        for name in sorted(files):
            if name in SKIP_NAMES:
                continue
            # If a pre-decoded .fhtex exists alongside a .png, only pack the .fhtex into game.pak
            if name.lower().endswith(".png") and (name[:-4] + ".fhtex") in file_set:
                skipped_replaced_pngs += 1
                continue
            full = Path(root) / name
            rel = full.relative_to(src_dir).as_posix()
            entries.append((rel, full))

    with open(pak_path, "wb") as out:
        # Reserve 24-byte header: magic(8) + count(u32) + reserved(u32) + toc_offset(u64)
        out.write(b"\x00" * 24)
        toc = []
        for rel, full in entries:
            data = full.read_bytes()
            offset = out.tell()
            out.write(data)
            toc.append((rel.encode("utf-8"), offset, len(data)))

        toc_offset = out.tell()
        for rel_b, offset, size in toc:
            out.write(struct.pack("<H", len(rel_b)))
            out.write(rel_b)
            out.write(struct.pack("<QQ", offset, size))

        out.seek(0)
        out.write(b"FHPAK001")
        out.write(struct.pack("<IIQ", len(toc), 0, toc_offset))

    pak_mb = pak_path.stat().st_size / (1024 * 1024)
    print(f"  Packed {len(entries)} files into single archive: {pak_path} ({pak_mb:.1f} MB)")


def main() -> int:
    parser = argparse.ArgumentParser(description="Prepare Fear & Hunger assets for QuickJS/Vita")
    parser.add_argument("--src", default="data/game/www", help="Source RPG Maker MV www directory")
    parser.add_argument("--dst", default="build/gamedata", help="Output directory")
    parser.add_argument("--pack", default="", help="Also pack into a single-file FHPAK archive (e.g. build/game.pak)")
    parser.add_argument("--no-fhtex", action="store_true", help="Skip pre-decoding hot PNGs to LZ4 .fhtex")
    parser.add_argument("--force", action="store_true", help="Overwrite existing output files")
    args = parser.parse_args()

    src_root = Path(args.src).resolve()
    dst_root = Path(args.dst).resolve()

    if not (src_root / "data" / "System.json").is_file():
        print(f"ERROR: Could not find {src_root / 'data' / 'System.json'}", file=sys.stderr)
        return 1

    with open(src_root / "data" / "System.json", "r", encoding="utf-8") as f:
        system_json = json.load(f)

    enc_key_hex = system_json.get("encryptionKey", "")
    key_bytes = bytes.fromhex(enc_key_hex) if enc_key_hex else b""
    if system_json.get("hasEncryptedImages") or system_json.get("hasEncryptedAudio"):
        if len(key_bytes) != 16:
            print("ERROR: System.json indicates encryption, but encryptionKey is invalid.", file=sys.stderr)
            return 1

    print(f"Preparing assets:\n  Source: {src_root}\n  Output: {dst_root}")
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
    if not args.no_fhtex:
        convert_hot_pngs_to_fhtex(dst_root, force=args.force)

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
        pack_directory(dst_root, Path(args.pack).resolve())
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
