import os
import struct
import tempfile
import unittest
import zipfile
from pathlib import Path

from tools import package_rg35xx as packager
from tools.puzzle_db import tsv_rows, write_database


class RG35XXPackageTests(unittest.TestCase):
    def test_stock_package_layout(self):
        with tempfile.TemporaryDirectory() as folder:
            build = Path(folder)
            elf = bytearray(64)
            elf[:6] = b"\x7fELF\x02\x01"
            struct.pack_into("<H", elf, 18, 183)
            (build / "pocket-chess").write_bytes(elf)
            (build / "engines").mkdir()
            for name in packager.ENGINE_FILES:
                (build / "engines" / name).write_bytes(elf if name == "stockfish-11" else b"engine fixture")
            source = build / "app-source.tar.gz"
            source.write_bytes(b"app source fixture")
            catalog = build / "sample.sqlite3"
            write_database(tsv_rows(packager.ROOT / "data/sample.tsv"), catalog)

            output = build / "stock.zip"
            rasterizer = Path(os.environ.get("POCKET_ASSET_RASTERIZER", packager.ROOT / "build/native/render-assets"))
            packager.package(build, output, rasterizer, source)

            with zipfile.ZipFile(output) as archive:
                entries = archive.namelist()
                launcher = "Roms/APPS/PocketChess.sh"
                payload = "Roms/APPS/pocket-chess/"
                self.assertEqual([name for name in entries if name.endswith(".sh")], [launcher])
                self.assertTrue(all(name.startswith((payload, "Roms/APPS/Imgs/")) or name == launcher
                                    for name in entries))
                self.assertNotIn(payload + "progress.sqlite3", entries)
                self.assertIn(b"--rg35xx-stock-volume", archive.read(launcher))
                self.assertNotIn(b"--profile-picker", archive.read(launcher))
                for name in (launcher, payload + "pocket-chess", payload + "engines/stockfish-11"):
                    self.assertEqual((archive.getinfo(name).external_attr >> 16) & 0o777, 0o755)
                self.assertEqual(archive.read(payload + "corresponding-app-source.tar.gz"), source.read_bytes())
                self.assertEqual(archive.read(payload + "data/puzzles.sqlite3"), catalog.read_bytes())
                for name in packager.ENGINE_FILES:
                    self.assertIn(payload + "engines/" + name, entries)
                self.assertFalse(any(name.lower().endswith(".svg") for name in entries))
                for size in (21, 32, 60, 90):
                    pieces = [entry for entry in archive.infolist()
                              if "/staunty/" in entry.filename and entry.filename.endswith(f".svg.{size}.rgba")]
                    self.assertEqual([entry.file_size for entry in pieces], [size * size * 4] * 12)
                for name in ("fire", "puzzle-success", "puzzle-failure"):
                    pixels = archive.read(payload + f"assets/ui/{name}.svg.128.gray.rgba")
                    self.assertEqual(len(pixels), 128 * 128 * 4)
                    self.assertTrue(any(pixels[3::4]))
