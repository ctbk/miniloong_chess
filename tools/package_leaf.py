#!/usr/bin/env python3
"""Package an already cross-compiled aarch64 Linux binary for Leaf."""
import argparse
from pathlib import Path
import struct
import zipfile
import sqlite3
from contextlib import closing
import json
import re
import os
import subprocess
if __package__:
    from .puzzle_db import APPLICATION_ID, SCHEMA_VERSION
else:
    from puzzle_db import APPLICATION_ID, SCHEMA_VERSION

ROOT = Path(__file__).resolve().parents[1]
DEFAULT_CATALOG = ROOT / "catalogs/puzzles-1000000.sqlite3"
DEFAULT_PUZZLE_COUNT = 1000000
# The pipeline can add up to 1,000 puzzles in each of the two highest streak bands.
DEFAULT_MAX_PUZZLE_COUNT = DEFAULT_PUZZLE_COUNT + 2000


def package(binary, output, catalog=None, engine_dir=None, rasterizer=None):
    with binary.open("rb") as stream:
        header = stream.read(64)
    if (len(header) < 64 or header[:6] != b"\x7fELF\x02\x01" or
            struct.unpack_from("<H", header, 18)[0] != 183):
        raise ValueError("Expected a 64-bit little-endian aarch64 ELF, not a host build")
    if binary.resolve() == output.resolve() or output.exists():
        raise ValueError("Choose a new ZIP output path; existing files are not overwritten")
    using_default = catalog is None
    if using_default:
        catalog = DEFAULT_CATALOG
        if not catalog.is_file():
            raise ValueError(
                f"Default 1M-puzzle catalog missing: {catalog}. Generate it first: "
                "uv run tools/puzzle_pipeline.py --min-popularity 80 --limit 1000000 "
                "--seed 42 --export 'catalogs/puzzles-{size}.sqlite3' "
                "(use --download first if the source is not cached), or pass --catalog FILE.")
    with closing(sqlite3.connect(catalog.resolve().as_uri() + "?mode=ro", uri=True)) as db:
        if (db.execute("PRAGMA application_id").fetchone()[0] != APPLICATION_ID or
                db.execute("PRAGMA user_version").fetchone()[0] != SCHEMA_VERSION or
                db.execute("PRAGMA integrity_check").fetchone()[0] != "ok"):
            raise ValueError("Unsupported or corrupt puzzle catalog; rebuild or use tools/upgrade_puzzle_db.py")
        db.execute("SELECT rating,puzzle_count FROM picker_ratings LIMIT 0")
        db.execute("SELECT theme,bits FROM picker_themes LIMIT 0")
        if using_default:
            if not DEFAULT_PUZZLE_COUNT <= db.execute("SELECT count(*) FROM puzzles").fetchone()[0] <= DEFAULT_MAX_PUZZLE_COUNT:
                raise ValueError("Default catalog must contain 1,000,000 to 1,002,000 puzzles; "
                                 "regenerate it or explicitly select another pack with --catalog FILE")
        elif not db.execute("SELECT 1 FROM puzzles LIMIT 1").fetchone():
            raise ValueError("Empty puzzle catalog")
    engine_dir = binary.parent / "engines" if engine_dir is None else engine_dir
    required = ("stockfish-11", "COPYING.txt", "corresponding-source.tar.gz", "README.md", "build-info.json", "SHA256SUMS")
    for name in required:
        if not (engine_dir / name).is_file():
            raise ValueError(f"Incomplete required engine bundle at {engine_dir}: missing {name}")
    with (engine_dir / "stockfish-11").open("rb") as stream:
        header = stream.read(64)
    if (len(header) < 64 or header[:6] != b"\x7fELF\x02\x01" or
            struct.unpack_from("<H", header, 18)[0] != 183):
        raise ValueError("Engine must be an aarch64 Linux ELF")
    rasterizer = Path(rasterizer or os.environ.get("POCKET_ASSET_RASTERIZER", ROOT / "build/native/render-assets"))
    if not rasterizer.is_file():
        raise ValueError("Missing host asset rasterizer; build render-assets in a native CMake build "
                         "and pass --rasterizer FILE (default: build/native/render-assets)")
    rasters = raster_assets(rasterizer)
    _write_package(binary, output, catalog, engine_dir, rasters)


def raster_assets(rasterizer):
    """Generate all textures at the exact sizes used by View, without new dependencies."""
    specs = [(f"staunty/{color}{piece}.svg", 90, False) for color in "wb" for piece in "PNBRQK"]
    specs += [(f"ui/{name}.svg", 128, False) for name in ("success", "promotion", "fire", "mate", "check", "puzzle-success", "puzzle-failure")]
    specs += [("ui/fire.svg", 128, True)]
    rasters = {}
    for name, size, gray in specs:
        pixels = subprocess.check_output([str(rasterizer.resolve()), str(ROOT / "assets" / name),
                                          str(size), "gray" if gray else "color"])
        if len(pixels) != size * size * 4:
            raise ValueError(f"Invalid generated raster: {name}")
        rasters[f"assets/{name}.{size}" + (".gray.rgba" if gray else ".rgba")] = pixels
    return rasters


def _write_package(binary, output, catalog, engine_dir, rasters):
    version = (ROOT / "VERSION").read_text().strip()
    if not re.fullmatch(r"\d+\.\d+\.\d+", version):
        raise ValueError("Invalid VERSION file")
    manifest = json.loads((ROOT / "packaging/leaf/pak.json").read_text().replace("@POCKET_CHESS_VERSION@", version))
    if manifest["version"] != "v" + version:
        raise ValueError("pak.json must use the VERSION template")
    output.parent.mkdir(parents=True, exist_ok=True)
    prefix = "Apps/mlp1/PocketChess.pak/"
    files = {
        "pocket-chess": binary,
        "pak.json": ROOT / "packaging/leaf/pak.json",
        "launch.sh": ROOT / "packaging/leaf/launch.sh",
        "icon.png": ROOT / "packaging/leaf/icon.png",
        "LICENSE": ROOT / "LICENSE",
        "LICENSING.md": ROOT / "LICENSING.md",
        "THIRD_PARTY.md": ROOT / "THIRD_PARTY.md",
        "sources.lock.json": ROOT / "sources.lock.json",
        "data/puzzles.sqlite3": catalog,
    }
    for name in ("stockfish-11", "COPYING.txt", "corresponding-source.tar.gz", "README.md", "build-info.json", "SHA256SUMS"):
        files["engines/" + name] = engine_dir / name
    for path in (ROOT / "assets").rglob("*"):
        if path.is_file() and path.suffix.lower() != ".mp3":
            files[path.relative_to(ROOT).as_posix()] = path
    for path in (ROOT / "vendor").glob("*.LICENSE"):
        files[path.relative_to(ROOT).as_posix()] = path
    mappings = ROOT / "gamecontrollerdb.txt"
    if mappings.is_file():
        files["gamecontrollerdb.txt"] = mappings
    with zipfile.ZipFile(output, "x", zipfile.ZIP_DEFLATED) as archive:
        for target, source in sorted(files.items()):
            entry = zipfile.ZipInfo(prefix + target)
            entry.create_system = 3
            entry.external_attr = (0o100755 if target in ("launch.sh", "pocket-chess", "engines/stockfish-11") else 0o100644) << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            if target == "pak.json":
                archive.writestr(entry, json.dumps(manifest, indent=2) + "\n")
            else:
                archive.writestr(entry, source.read_bytes())
        for target, pixels in sorted(rasters.items()):
            entry = zipfile.ZipInfo(prefix + target)
            entry.create_system = 3
            entry.external_attr = 0o100644 << 16
            entry.compress_type = zipfile.ZIP_DEFLATED
            archive.writestr(entry, pixels)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("binary", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--catalog", type=Path,
                        help="override the default 1M catalog at catalogs/puzzles-1000000.sqlite3")
    parser.add_argument("--engine-dir", type=Path,
                         help="override the required bundle location (default: engines/ beside the binary)")
    parser.add_argument("--rasterizer", type=Path,
                        help="native render-assets executable (default: build/native/render-assets)")
    args = parser.parse_args()
    try:
        package(args.binary, args.output, args.catalog, args.engine_dir, args.rasterizer)
    except (OSError, ValueError, sqlite3.Error, subprocess.CalledProcessError) as error:
        parser.exit(1, f"error: {error}\n")
    print(f"Created {args.output}; extract at the SD-card root")


if __name__ == "__main__":
    main()
