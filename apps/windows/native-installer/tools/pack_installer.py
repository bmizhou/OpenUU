#!/usr/bin/env python3
"""Pack an OpenUU Windows distribution folder into a self-extracting setup.

Layout of the produced executable:

    [bootstrapper exe][xz payload][0-7 zero bytes][trailer]

trailer (56 bytes, little-endian):
    char[8]  magic        "OUPK0001"
    uint64   payload_off  offset of the xz stream from file start
    uint64   payload_size size of the xz stream
    byte[32] payload_sha  SHA-256 of the xz stream

The xz stream decompresses to:
    char[4]  "OUPM"
    uint32   manifest_len
    byte[]   manifest (UTF-8 JSON: {"format":1,"version":..,"files":[{"path","size","sha256"}]})
    byte[]   file contents, concatenated in manifest order

Only the Python standard library is used.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import lzma
import struct
import sys
import time
from pathlib import Path

MAGIC = b"OUPK0001"
TRAILER = struct.Struct("<8sQQ32s")
CHANNELS = {"windows": 10240}
SKIP_NAMES = {".openuu-files", "uninstall.exe"}
SKIP_DIRS = {".openuu-setup", "logs"}
SKIP_EXTS = {".log", ".dmp", ".tmp", ".pdb", ".bat"}


def should_skip_file(rel: Path) -> bool:
    name = rel.name.lower()
    if rel.as_posix().lower() in SKIP_NAMES or name in SKIP_NAMES:
        return True
    if rel.suffix.lower() in SKIP_EXTS:
        return True
    if ".log." in name:
        return True
    return False


def collect(source_dir: Path) -> list[tuple[Path, str]]:
    if not source_dir.is_dir():
        raise SystemExit(f"missing source directory: {source_dir}")
    all_files: list[tuple[Path, str]] = []
    for path in source_dir.rglob("*"):
        if not path.is_file():
            continue
        rel = path.relative_to(source_dir)
        if any(part.lower() in SKIP_DIRS for part in rel.parts):
            continue
        if should_skip_file(rel):
            continue
        all_files.append((path, rel.as_posix()))

    if not any(dest.lower() == "openuu.exe" for _, dest in all_files):
        raise SystemExit(f"OpenUU.exe not found in {source_dir}")

    # Group EXEs/DLLs first so the solid LZMA2 window shares common code pages.
    def sort_key(item: tuple[Path, str]) -> tuple[int, str]:
        dest = item[1].lower()
        if dest.endswith(".exe"):
            return (0, dest)
        if dest.endswith(".dll"):
            return (1, dest)
        return (2, dest)

    all_files.sort(key=sort_key)
    return all_files


def payload_dictionary_size(raw_size: int) -> int:
    return max(4096, min(64 << 20, 1 << (max(raw_size, 1) - 1).bit_length()))


def build_payload(items: list[tuple[Path, str]], version: str, channel: str = "windows", level: int = 9) -> tuple[bytes, dict]:
    files, blobs = [], []
    for src, dest in items:
        data = src.read_bytes()
        mtime_ft = max(0, (src.stat().st_mtime_ns // 100) + 116444736000000000)
        files.append({"path": dest, "size": len(data), "sha256": hashlib.sha256(data).hexdigest(), "mtime": mtime_ft})
        blobs.append(data)
    manifest = {
        "format": 1,
        "version": version,
        "channel": channel,
        "min_windows_build": CHANNELS[channel],
        "files": files,
    }
    mbytes = json.dumps(manifest, ensure_ascii=False, separators=(",", ":")).encode("utf-8")
    raw = b"OUPM" + struct.pack("<I", len(mbytes)) + mbytes + b"".join(blobs)
    preset = level | (lzma.PRESET_EXTREME if level >= 7 else 0)
    filters = [
        {"id": lzma.FILTER_X86},
        {
            "id": lzma.FILTER_LZMA2,
            "preset": preset,
            "dict_size": payload_dictionary_size(len(raw)),
            "nice_len": 273,
        },
    ]
    xz = lzma.compress(raw, format=lzma.FORMAT_XZ, check=lzma.CHECK_CRC64, filters=filters)
    return xz, {"raw": len(raw), "xz": len(xz), "files": len(files)}


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    default_source = str(Path(__file__).resolve().parents[4] / "build" / "OpenUU-Windows-WgcTest")
    ap.add_argument("--source", default=default_source, help="OpenUU Windows application directory to pack")
    ap.add_argument("--stub", required=True, help="bootstrapper executable (openuu_setup.exe)")
    ap.add_argument("--version", required=True)
    ap.add_argument("--out", required=True)
    ap.add_argument("--channel", choices=sorted(CHANNELS), default="windows")
    ap.add_argument("--level", type=int, default=9, help="LZMA2 compression level (0-9, default 9)")
    args = ap.parse_args()

    source_dir = Path(args.source).resolve()
    stub = Path(args.stub).resolve()
    if not stub.is_file():
        raise SystemExit(f"missing bootstrapper stub: {stub}")

    started = time.time()
    items = collect(source_dir)
    xz, stats = build_payload(items, args.version, args.channel, args.level)
    stub_bytes = stub.read_bytes()
    trailer = TRAILER.pack(MAGIC, len(stub_bytes), len(xz), hashlib.sha256(xz).digest())
    pad = b"\0" * (-(len(stub_bytes) + len(xz) + TRAILER.size) % 8)

    out = Path(args.out)
    out.parent.mkdir(parents=True, exist_ok=True)
    out.write_bytes(stub_bytes + xz + pad + trailer)
    total = out.stat().st_size
    print(
        f"source={source_dir} files={stats['files']} raw={stats['raw']} xz={stats['xz']} "
        f"stub={len(stub_bytes)} total={total} ({total / 1048576:.2f} MiB) in {time.time() - started:.1f}s -> {out}"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main())
