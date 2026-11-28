import json
import io
import os
from pathlib import Path
import struct
import subprocess
import tempfile
import unittest
import zipfile
import sqlite3
import zlib
import wave
from contextlib import closing, redirect_stderr
from unittest.mock import patch
from tools import package_leaf as packager
from tools.puzzle_db import tsv_rows, write_database


class LeafPackageTests(unittest.TestCase):
    def test_launcher_replaces_previous_session_log(self):
        launcher = (packager.ROOT / "packaging/leaf/launch.sh").read_text()
        # Execute the real launcher's logging setup, without staging/running the app.
        setup = launcher.split("# History is separate", 1)[0]
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            log = root / "pocket-chess.txt"
            log.write_text("old session\n" * 100)
            environment = dict(os.environ, LOGS_PATH=str(root))
            subprocess.run(["/bin/sh", "-c", setup + '\nprintf "new session\\n"\n',
                            str(packager.ROOT / "packaging/leaf/launch.sh")],
                           env=environment, check=True)
            self.assertEqual(log.read_text(), "new session\n")

    def make_binary(self, path):
        # Synthetic header tests packaging only, not executable validity.
        header = bytearray(64)
        header[:6] = b"\x7fELF\x02\x01"
        struct.pack_into("<H", header, 18, 183)
        path.write_bytes(header)

    def test_reject_host_binary(self):
        with tempfile.TemporaryDirectory() as folder:
            binary, output = Path(folder) / "binary", Path(folder) / "out.zip"
            binary.write_bytes(b"not an ARM ELF")
            with self.assertRaises(ValueError):
                packager.package(binary, output)
            self.assertFalse(output.exists())

    def make_engine_bundle(self, directory):
        directory.mkdir()
        self.make_binary(directory / "stockfish-11")
        for name in ("COPYING.txt", "corresponding-source.tar.gz", "README.md", "build-info.json", "SHA256SUMS"):
            (directory / name).write_bytes(b"fixture")

    def test_engine_is_required_and_includes_source(self):
        with tempfile.TemporaryDirectory() as folder:
            root = Path(folder)
            binary, output = root / "binary", root / "dev.zip"
            self.make_binary(binary)
            catalog = root / "sample.sqlite3"
            write_database(tsv_rows(packager.ROOT / "data/sample.tsv"), catalog)
            engines = root / "engines"
            with self.assertRaisesRegex(ValueError, "Incomplete required engine bundle"):
                packager.package(binary, output, catalog)
            self.assertFalse(output.exists())
            self.make_engine_bundle(engines)
            (engines / "COPYING.txt").unlink()
            with self.assertRaisesRegex(ValueError, "missing COPYING.txt"):
                packager.package(binary, output, catalog)
            self.assertFalse(output.exists())
            (engines / "COPYING.txt").write_bytes(b"fixture")
            packager.package(binary, output, catalog)
            prefix = "Apps/mlp1/PocketChess.pak/engines/"
            with zipfile.ZipFile(output) as archive:
                self.assertEqual(archive.read(prefix + "corresponding-source.tar.gz"), b"fixture")
                self.assertEqual((archive.getinfo(prefix + "stockfish-11").external_attr >> 16) & 0o777, 0o755)
            (engines / "stockfish-11").write_bytes(b"macOS binary")
            with self.assertRaisesRegex(ValueError, "aarch64 Linux ELF"):
                packager.package(binary, root / "bad.zip", catalog, engines)

    def test_package_layout_and_permissions(self):
        with tempfile.TemporaryDirectory() as folder:
            binary, output = Path(folder) / "binary", Path(folder) / "out.zip"
            self.make_binary(binary)
            custom = Path(folder) / "sample.sqlite3"
            write_database(tsv_rows(packager.ROOT / "data/sample.tsv"), custom)
            self.make_engine_bundle(binary.parent / "engines")
            packager.package(binary, output, custom)
            prefix = "Apps/mlp1/PocketChess.pak/"
            with zipfile.ZipFile(output) as archive:
                manifest = json.loads(archive.read(prefix + "pak.json"))
                self.assertEqual(manifest["platform"], "mlp1")
                self.assertEqual(manifest["icon"], "icon.png")
                icon = archive.read(prefix + manifest["icon"])
                self.assertEqual(icon[:8], b"\x89PNG\r\n\x1a\n")
                self.assertEqual(struct.unpack_from(">IIBB", icon, 16), (256, 256, 8, 6))
                self.assertEqual(icon, (packager.ROOT / "packaging/leaf/icon.png").read_bytes())
                # The checked-in icon is valid RGBA PNG, with transparent margins
                # and an opaque white pawn, rather than an empty placeholder.
                position, compressed = 8, b""
                while position < len(icon):
                    length = struct.unpack_from(">I", icon, position)[0]
                    name = icon[position+4:position+8]
                    data = icon[position+8:position+8+length]
                    crc = struct.unpack_from(">I", icon, position+8+length)[0]
                    self.assertEqual(crc, zlib.crc32(name + data))
                    if name == b"IDAT":
                        compressed += data
                    position += length + 12
                pixels = zlib.decompress(compressed)
                self.assertEqual(len(pixels), 256 * (1 + 256 * 4))
                self.assertEqual(pixels[4], 0)  # first pixel alpha
                center = 128 * 1025 + 1 + 128 * 4
                self.assertEqual(pixels[center+3], 255)
                self.assertEqual(manifest["version"], "v" + (packager.ROOT / "VERSION").read_text().strip())
                self.assertIn(prefix + "assets/staunty/wK.svg", archive.namelist())
                for name in ("LICENSE", "LICENSING.md", "THIRD_PARTY.md", "sources.lock.json"):
                    self.assertEqual(archive.read(prefix + name), (packager.ROOT / name).read_bytes())
                self.assertIn(b"GNU GENERAL PUBLIC LICENSE", archive.read(prefix + "LICENSE"))
                self.assertIn(b"GPL-3.0-or-later", archive.read(prefix + "LICENSING.md"))
                self.assertIn(prefix + "assets/ui/success.svg", archive.namelist())
                self.assertIn(prefix + "assets/ui/fire.svg", archive.namelist())
                rasters = [name for name in archive.namelist() if name.endswith(".rgba")]
                self.assertIn(prefix + "assets/ui/mate.svg", archive.namelist())
                self.assertIn(prefix + "assets/ui/chessground.LICENSE", archive.namelist())
                self.assertIn(prefix + "assets/ui/chessground-glyph.ts", archive.namelist())
                self.assertIn(prefix + "assets/ui/check.svg", archive.namelist())
                self.assertIn(prefix + "assets/ui/check.svg.128.rgba", rasters)
                for name in ("puzzle-success", "puzzle-failure"):
                    self.assertIn(prefix + f"assets/ui/{name}.svg", archive.namelist())
                    self.assertIn(prefix + f"assets/ui/{name}.svg.128.rgba", rasters)
                self.assertEqual(len(rasters), 20)
                for name in rasters:
                    size = 90 if "/staunty/" in name else 128
                    self.assertEqual(len(archive.read(name)), size * size * 4)
                fire = archive.read(prefix + "assets/ui/fire.svg.128.gray.rgba")
                self.assertTrue(any(fire[3::4]))
                self.assertEqual(fire[0::4], fire[1::4])
                self.assertEqual(fire[1::4], fire[2::4])
                self.assertLess(sum(len(archive.read(name)) for name in rasters), 900 * 1024)
                self.assertIn(prefix + "assets/ui/twemoji.LICENSE", archive.namelist())
                self.assertEqual(archive.read(prefix + "vendor/qrcodegen.LICENSE"),
                                 (packager.ROOT / "vendor/qrcodegen.LICENSE").read_bytes())
                self.assertIn(b"Project Nayuki", archive.read(prefix + "vendor/qrcodegen.LICENSE"))
                self.assertIn(prefix + "data/puzzles.sqlite3", archive.namelist())
                self.assertNotIn(prefix + "data/sample.tsv", archive.namelist())
                self.assertFalse(any(name.lower().endswith(".mp3") for name in archive.namelist()))
                sound_bytes = 0
                for name in ("move", "solution", "streak-failure"):
                    pcm = archive.read(prefix + "assets/sounds/" + name + ".wav")
                    sound_bytes += len(pcm)
                    with wave.open(io.BytesIO(pcm), "rb") as sound:
                        self.assertEqual((sound.getframerate(), sound.getnchannels(), sound.getsampwidth()), (22050, 1, 2))
                        self.assertEqual(sound.getcomptype(), "NONE")
                        self.assertGreater(sound.getnframes(), 0)
                        self.assertLess(sound.getnframes(), (5 if name == "streak-failure" else 2)*22050)
                self.assertLess(sound_bytes, 250000, "Bundled predecoded audio stays small")
                self.assertIn(prefix + "assets/sounds/README.md", archive.namelist())
                self.assertIn(prefix + "assets/sounds/CC-BY-NC-SA-4.0.txt", archive.namelist())
                self.assertIn(b"Attribution-NonCommercial-ShareAlike 4.0", archive.read(prefix + "assets/sounds/CC-BY-NC-SA-4.0.txt"))
                self.assertIn(prefix + "engines/stockfish-11", archive.namelist())
                self.assertIn(prefix + "engines/COPYING.txt", archive.namelist())
                self.assertFalse(any("progress.sqlite3" in name for name in archive.namelist()))
                catalog = Path(folder) / "puzzles.sqlite3"
                catalog.write_bytes(archive.read(prefix + "data/puzzles.sqlite3"))
                with closing(sqlite3.connect(catalog)) as db:
                    self.assertEqual(db.execute("SELECT count(*) FROM puzzles").fetchone()[0], 10)
                self.assertEqual((archive.getinfo(prefix + "launch.sh").external_attr >> 16) & 0o777, 0o755)
            with self.assertRaises(ValueError):
                packager.package(binary, output, custom)

    def test_default_catalog_configuration(self):
        self.assertEqual(packager.DEFAULT_CATALOG, packager.ROOT / "build/puzzles-1000000.sqlite3")
        self.assertEqual(packager.DEFAULT_PUZZLE_COUNT, 1000000)
        self.assertEqual(packager.DEFAULT_MAX_PUZZLE_COUNT, 1002000)

    def test_default_bundles_catalog_unchanged(self):
        with tempfile.TemporaryDirectory() as folder:
            binary, output = Path(folder) / "binary", Path(folder) / "out.zip"
            catalog = Path(folder) / "puzzles-10000.sqlite3"
            self.make_binary(binary)
            sample = next(tsv_rows(packager.ROOT / "data/sample.tsv"))
            self.make_engine_bundle(binary.parent / "engines")
            write_database(([f"fixture-{index}"] + sample[1:] for index in range(10000)), catalog)
            # Exercise default packaging with a small fixture, not a million-row catalog.
            with patch.object(packager, "DEFAULT_CATALOG", catalog), \
                    patch.object(packager, "DEFAULT_PUZZLE_COUNT", 10000):
                packager.package(binary, output)
            with zipfile.ZipFile(output) as archive:
                self.assertEqual(archive.read("Apps/mlp1/PocketChess.pak/data/puzzles.sqlite3"),
                                 catalog.read_bytes())
            with closing(sqlite3.connect(catalog)) as db:
                self.assertEqual(db.execute("SELECT count(*) FROM puzzles").fetchone()[0], 10000)

    def test_missing_default_fails_without_fallback_or_output(self):
        with tempfile.TemporaryDirectory() as folder:
            binary, output = Path(folder) / "binary", Path(folder) / "out.zip"
            missing = Path(folder) / "missing.sqlite3"
            self.make_binary(binary)
            with patch.object(packager, "DEFAULT_CATALOG", missing):
                with self.assertRaisesRegex(ValueError, "Generate it first.*puzzle_pipeline.py"):
                    packager.package(binary, output)
            self.assertFalse(output.exists())
            self.assertFalse(missing.exists())

    def test_default_rejects_undersized_catalog(self):
        with tempfile.TemporaryDirectory() as folder:
            binary, output = Path(folder) / "binary", Path(folder) / "out.zip"
            catalog = Path(folder) / "sample.sqlite3"
            self.make_binary(binary)
            write_database(tsv_rows(packager.ROOT / "data/sample.tsv"), catalog)
            with patch.object(packager, "DEFAULT_CATALOG", catalog):
                with self.assertRaisesRegex(ValueError, "1,000,000 to 1,002,000"):
                    packager.package(binary, output)
            self.assertFalse(output.exists())

    def test_default_accepts_enrichment_and_rejects_excess(self):
        with tempfile.TemporaryDirectory() as folder:
            binary = Path(folder) / "binary"
            catalog = Path(folder) / "sample.sqlite3"
            self.make_binary(binary)
            self.make_engine_bundle(binary.parent / "engines")
            write_database(tsv_rows(packager.ROOT / "data/sample.tsv"), catalog)
            # Scale the 1M + up-to-2K range down to the ten-row fixture.
            for minimum, maximum in ((10, 12), (9, 11), (8, 10), (7, 9)):
                with self.subTest(minimum=minimum, maximum=maximum), \
                        patch.object(packager, "DEFAULT_CATALOG", catalog), \
                        patch.object(packager, "DEFAULT_PUZZLE_COUNT", minimum), \
                        patch.object(packager, "DEFAULT_MAX_PUZZLE_COUNT", maximum):
                    output = Path(folder) / f"out-{minimum}.zip"
                    if maximum < 10:
                        with self.assertRaisesRegex(ValueError, "1,000,000 to 1,002,000"):
                            packager.package(binary, output)
                        self.assertFalse(output.exists())
                    else:
                        packager.package(binary, output)
                        self.assertTrue(output.exists())

    def test_cli_missing_default_has_actionable_error(self):
        with tempfile.TemporaryDirectory() as folder:
            binary, output = Path(folder) / "binary", Path(folder) / "out.zip"
            self.make_binary(binary)
            stderr = io.StringIO()
            with patch.object(packager, "DEFAULT_CATALOG", Path(folder) / "missing.sqlite3"), \
                    patch("sys.argv", ["package_leaf.py", str(binary), str(output)]), \
                    redirect_stderr(stderr):
                with self.assertRaises(SystemExit) as error:
                    packager.main()
            self.assertEqual(error.exception.code, 1)
            self.assertIn("--catalog FILE", stderr.getvalue())
            self.assertIn("puzzle_pipeline.py", stderr.getvalue())
            self.assertNotIn("Traceback", stderr.getvalue())
            self.assertFalse(output.exists())
