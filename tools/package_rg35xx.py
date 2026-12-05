#!/usr/bin/env python3
"""Package Pocket Chess for stock firmware on the AArch64 RG35XX 2024."""
import argparse
from pathlib import Path
import shutil
import sqlite3
import struct
import subprocess
import zipfile
from contextlib import closing

if __package__:
    from .puzzle_db import APPLICATION_ID, SCHEMA_VERSION
else:
    from puzzle_db import APPLICATION_ID, SCHEMA_VERSION


ROOT = Path(__file__).resolve().parents[1]
APPS = "Roms/APPS/"
PAYLOAD = APPS + "pocket-chess/"
ENGINE_FILES = ("stockfish-11", "COPYING.txt", "corresponding-source.tar.gz",
                "README.md", "build-info.json", "SHA256SUMS")


def require_aarch64(path):
    with path.open("rb") as stream:
        header = stream.read(64)
    if (len(header) < 64 or header[:6] != b"\x7fELF\x02\x01" or
            struct.unpack_from("<H", header, 18)[0] != 183):
        raise ValueError(f"{path}: expected an AArch64 Linux ELF")


def check_catalog(path):
    with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)) as db:
        if (db.execute("PRAGMA application_id").fetchone()[0] != APPLICATION_ID or
                db.execute("PRAGMA user_version").fetchone()[0] != SCHEMA_VERSION or
                db.execute("PRAGMA quick_check").fetchone()[0] != "ok"):
            raise ValueError(f"{path}: unsupported or corrupt puzzle catalog")
        if not db.execute("SELECT 1 FROM puzzles LIMIT 1").fetchone():
            raise ValueError(f"{path}: empty puzzle catalog")


def package(build, output, rasterizer, source_archive, catalog=None):
    binary = build / "pocket-chess"
    require_aarch64(binary)
    require_aarch64(build / "engines/stockfish-11")
    catalog = catalog if catalog is not None else build / "sample.sqlite3"
    check_catalog(catalog)
    files = {
        APPS + "PocketChess.sh": ROOT / "packaging/rg35xx/PocketChess.sh",
        APPS + "Imgs/PocketChess.png": ROOT / "packaging/leaf/icon.png",
        PAYLOAD + "pocket-chess": binary,
        PAYLOAD + "gamecontrollerdb.txt": ROOT / "packaging/rg35xx/gamecontrollerdb.txt",
        PAYLOAD + "data/puzzles.sqlite3": catalog,
        PAYLOAD + "corresponding-app-source.tar.gz": source_archive,
    }
    for name in ("LICENSE", "LICENSING.md", "THIRD_PARTY.md", "sources.lock.json"):
        files[PAYLOAD + name] = ROOT / name
    for name in ENGINE_FILES:
        files[PAYLOAD + "engines/" + name] = build / "engines" / name
    for path in (ROOT / "assets").rglob("*"):
        relative = path.relative_to(ROOT)
        if path.is_file() and not any(part.startswith(".") for part in relative.parts) and path.suffix.lower() != ".mp3":
            files[PAYLOAD + relative.as_posix()] = path
    for path in (ROOT / "vendor").glob("*.LICENSE"):
        files[PAYLOAD + "vendor/" + path.name] = path

    rasters = {}
    for color in "wb":
        for piece in "PNBRQK":
            name = f"assets/staunty/{color}{piece}.svg"
            for size in (60, 21):
                data = subprocess.check_output([str(rasterizer.resolve()), str(ROOT / name), str(size), "color"])
                if len(data) != size * size * 4:
                    raise ValueError(f"Incorrect raster dimensions: {name} ({size}px)")
                rasters[PAYLOAD + f"{name}.{size}.rgba"] = data

    executables = {APPS + "PocketChess.sh", PAYLOAD + "pocket-chess", PAYLOAD + "engines/stockfish-11"}
    missing = [str(path) for path in files.values() if not path.is_file()]
    if missing:
        raise ValueError("Missing package files: " + ", ".join(missing))
    output.parent.mkdir(parents=True, exist_ok=True)
    with zipfile.ZipFile(output, "x", zipfile.ZIP_DEFLATED) as archive:
        for target, path in sorted(files.items()):
            entry = zipfile.ZipInfo(target)
            entry.create_system = 3
            entry.external_attr = (0o100755 if target in executables else 0o100644) << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            entry.file_size = path.stat().st_size
            with path.open("rb") as source, archive.open(entry, "w") as member:
                shutil.copyfileobj(source, member)
        for target, pixels in sorted(rasters.items()):
            archive.writestr(target, pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build_dir", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--rasterizer", type=Path, default=ROOT / "build/native/render-assets")
    parser.add_argument("--source-archive", type=Path, required=True,
                        help="exact corresponding app source and build instructions")
    parser.add_argument("--catalog", type=Path, help="validated SQLite catalog (default: build directory sample.sqlite3)")
    args = parser.parse_args()
    try:
        package(args.build_dir, args.output, args.rasterizer, args.source_archive, catalog=args.catalog)
    except (OSError, ValueError, sqlite3.Error, subprocess.CalledProcessError) as error:
        parser.exit(1, f"error: {error}\n")


if __name__ == "__main__":
    main()
