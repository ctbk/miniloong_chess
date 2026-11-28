"""Offline catalog integrity, 100K indexed-query fixtures, and runtime validation."""
import hashlib
import os
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import time
import unittest
from unittest.mock import patch
from contextlib import closing
from tools.puzzle_db import APPLICATION_ID, SCHEMA_VERSION, SCHEMA, STREAK_BANDS, random_order, streak_band, tsv_rows, write_database
from tools.upgrade_puzzle_db import upgrade_catalog

ROOT = Path(__file__).resolve().parents[1]
BINARY = os.environ.get("POCKET_CHESS_BINARY")


class CatalogTests(unittest.TestCase):
    def test_indexed_random_order_is_reproducible(self):
        rows = list(tsv_rows(ROOT / "data/sample.tsv"))
        with tempfile.TemporaryDirectory() as folder:
            mappings = []
            for i, contents in enumerate((rows, list(reversed(rows)))):
                path = Path(folder) / f"catalog-{i}.sqlite3"
                write_database(contents, path)
                with closing(sqlite3.connect(path)) as db:
                    values = dict(db.execute("SELECT id,random_order FROM puzzles"))
                    self.assertEqual(values, {row[0]: random_order(row[0]) for row in rows})
                    self.assertTrue(all(0 <= v <= (1 << 63)-1 for v in values.values()))
                    self.assertEqual(len(set(values.values())), len(rows))
                    self.assertEqual([r[2] for r in db.execute("PRAGMA index_info(puzzles_random)")],
                                     ["random_order", "puzzle_key"])
                    plan = " ".join(str(r) for r in db.execute(
                        "EXPLAIN QUERY PLAN SELECT puzzle_key FROM puzzles WHERE random_order>? "
                        "ORDER BY random_order,puzzle_key LIMIT 1", (0,)))
                    self.assertIn("SEARCH", plan)
                    self.assertIn("puzzles_random", plan)
                    self.assertNotIn("TEMP B-TREE", plan)
                    with self.assertRaises(sqlite3.IntegrityError):
                        db.execute("UPDATE puzzles SET random_order=-1")
                    mappings.append(values)
            self.assertEqual(*mappings, "Shuffle keys must not depend on export row order")

    @staticmethod
    def legacy_catalog(path, version=1):
        rows = list(tsv_rows(ROOT / "data/sample.tsv"))[:3]
        legacy_schema = SCHEMA.replace(
            f",\n    streak_band INTEGER NOT NULL CHECK(streak_band BETWEEN -1 AND {len(STREAK_BANDS)-1})", "")
        if version == 1:
            legacy_schema = legacy_schema.replace(",\n    random_order INTEGER NOT NULL CHECK(random_order >= 0)", "")
        with closing(sqlite3.connect(path)) as db, db:
            db.executescript(legacy_schema)
            for key, row in zip((1, 7, 100), rows):
                values = (key, *row) if version == 1 else (key, *row, key * 123)
                db.execute("INSERT INTO puzzles VALUES(" + ",".join("?" for _ in values) + ")", values)
                db.executemany("INSERT INTO puzzle_themes VALUES(?,?,?)",
                               ((theme, int(row[3]), key) for theme in set(row[4].split())))
            db.execute("CREATE INDEX puzzles_rating ON puzzles(rating,puzzle_key)")
            db.execute("CREATE TABLE extra_metadata(value TEXT)")
            db.execute("INSERT INTO extra_metadata VALUES('keep me')")
            db.execute(f"PRAGMA application_id={APPLICATION_ID}")
            if version == 2:
                db.execute("CREATE INDEX puzzles_random ON puzzles(random_order,puzzle_key)")
            db.execute(f"PRAGMA user_version={version}")

    def test_upgrade_preserves_content_and_is_idempotent(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "legacy.sqlite3"
            self.legacy_catalog(path)
            with closing(sqlite3.connect(path)) as db:
                puzzles = db.execute("SELECT * FROM puzzles ORDER BY puzzle_key").fetchall()
                themes = db.execute("SELECT * FROM puzzle_themes ORDER BY theme,rating,puzzle_key").fetchall()
            self.assertTrue(upgrade_catalog(path))
            with closing(sqlite3.connect(path)) as db:
                self.assertEqual(db.execute("PRAGMA user_version").fetchone()[0], SCHEMA_VERSION)
                self.assertEqual(db.execute("SELECT puzzle_key,id,fen,moves,rating,themes FROM puzzles ORDER BY puzzle_key").fetchall(), puzzles)
                self.assertEqual(db.execute("SELECT * FROM puzzle_themes ORDER BY theme,rating,puzzle_key").fetchall(), themes)
                self.assertEqual(db.execute("SELECT value FROM extra_metadata").fetchone()[0], "keep me")
                self.assertEqual(dict(db.execute("SELECT id,random_order FROM puzzles")),
                                 {row[1]: random_order(row[1]) for row in puzzles})
                self.assertEqual([r[2] for r in db.execute("PRAGMA index_info(puzzles_random)")], ["random_order", "puzzle_key"])
                self.assertEqual(db.execute("PRAGMA integrity_check").fetchone()[0], "ok")
            content = path.read_bytes()
            self.assertFalse(upgrade_catalog(path))
            self.assertEqual(path.read_bytes(), content)

    def test_streak_band_boundaries_and_index(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        ratings = {999: -1, 1000: 0, 1099: 0, 1100: 1, 1199: 1, 1200: -1,
                   1269: -1, 1270: 2, 1339: 2, 1340: -1, 2650: 12, 2799: 12, 2800: -1}
        self.assertEqual(sum(quota for _, _, quota in STREAK_BANDS), 149)
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "bands.sqlite3"
            write_database(([f"band-{rating}", row[1], row[2], str(rating), "equality"]
                            for rating in ratings), path)
            with closing(sqlite3.connect(path)) as db:
                self.assertEqual(dict(db.execute("SELECT rating,streak_band FROM puzzles")), ratings)
                self.assertEqual([r[2] for r in db.execute("PRAGMA index_info(puzzles_streak_band)")],
                                 ["streak_band", "random_order", "puzzle_key"])
                for comparison in (">", "<="):
                    plan = " ".join(str(r) for r in db.execute(
                        "EXPLAIN QUERY PLAN SELECT puzzle_key,id,fen,moves,rating,themes FROM puzzles "
                        f"INDEXED BY puzzles_streak_band WHERE streak_band=? AND random_order{comparison}? "
                        "ORDER BY random_order,puzzle_key", (0, 123)))
                    self.assertIn("SEARCH", plan)
                    self.assertIn("streak_band=? AND random_order", plan)
                    self.assertNotIn("TEMP B-TREE", plan)

    def test_v2_upgrade_preserves_existing_shuffle_keys(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "v2.sqlite3"
            self.legacy_catalog(path, version=2)
            path.chmod(0o640)
            with closing(sqlite3.connect(path)) as db:
                before = db.execute("SELECT * FROM puzzles ORDER BY puzzle_key").fetchall()
            self.assertTrue(upgrade_catalog(path))
            with closing(sqlite3.connect(path)) as db:
                self.assertEqual(db.execute("SELECT puzzle_key,id,fen,moves,rating,themes,random_order "
                                            "FROM puzzles ORDER BY puzzle_key").fetchall(), before)
                self.assertEqual(db.execute("SELECT streak_band FROM puzzles ORDER BY puzzle_key").fetchall(),
                                 [(streak_band(row[4]),) for row in before])
                self.assertEqual(db.execute("PRAGMA user_version").fetchone()[0], SCHEMA_VERSION)
            self.assertEqual(path.stat().st_mode & 0o777, 0o640)
            before = path.read_bytes()
            self.assertFalse(upgrade_catalog(path))
            self.assertEqual(path.read_bytes(), before)

    def test_v3_upgrade_builds_exact_bitmaps_without_changing_puzzles(self):
        # Unsorted ratings, tied ratings, overlapping themes, an untagged row,
        # and enough positions to cross a byte boundary with padding.
        first = next(tsv_rows(ROOT / "data/sample.tsv"))
        rows = [(f"bitmap-{i}", first[1], first[2], str(0 if i % 3 == 0 else 4000),
                 ("a b", "a", "b", "")[i % 4]) for i in range(11)]
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "v3.sqlite3"
            write_database(rows, path)
            with closing(sqlite3.connect(path)) as db, db:
                expected = dict(db.execute("SELECT theme,bits FROM picker_themes"))
                db.execute("DROP TABLE picker_themes")
                db.execute("DROP TABLE picker_ratings")
                db.execute("PRAGMA user_version=3")
                puzzles = db.execute("SELECT * FROM puzzles ORDER BY puzzle_key").fetchall()
                memberships = set(db.execute("SELECT theme,puzzle_key FROM puzzle_themes"))
                ranked = [row[0] for row in db.execute("SELECT puzzle_key FROM puzzles ORDER BY rating,puzzle_key")]
            self.assertTrue(upgrade_catalog(path))
            with closing(sqlite3.connect(path)) as db:
                self.assertEqual(db.execute("SELECT * FROM puzzles ORDER BY puzzle_key").fetchall(), puzzles)
                self.assertEqual(dict(db.execute("SELECT rating,puzzle_count FROM picker_ratings")), {0: 4, 4000: 7})
                actual = dict(db.execute("SELECT theme,bits FROM picker_themes"))
                self.assertEqual(actual, expected)
                for theme, bits in actual.items():
                    decoded = int.from_bytes(bits, "little")
                    self.assertEqual(decoded >> len(rows), 0)
                    self.assertEqual({key for i, key in enumerate(ranked) if decoded & (1 << i)},
                                     {key for token, key in memberships if theme == token})

    def test_v2_failed_band_upgrade_is_atomic(self):
        from tools.puzzle_db import add_streak_bands
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "v2.sqlite3"
            self.legacy_catalog(path, version=2)
            before = path.read_bytes()
            def fail_after_population(db):
                add_streak_bands(db)
                raise ValueError("injected band failure")
            with patch("tools.upgrade_puzzle_db.add_streak_bands", side_effect=fail_after_population):
                with self.assertRaisesRegex(ValueError, "injected band failure"):
                    upgrade_catalog(path)
            self.assertEqual(path.read_bytes(), before)
            self.assertEqual(list(Path(folder).iterdir()), [path])

    def test_upgrade_accepts_experimental_band_copy(self):
        from tools.puzzle_db import add_streak_bands
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "experimental.sqlite3"
            self.legacy_catalog(path, version=2)
            with closing(sqlite3.connect(path)) as db, db:
                add_streak_bands(db)
                db.execute("UPDATE puzzles SET streak_band=-1")
            self.assertTrue(upgrade_catalog(path))
            with closing(sqlite3.connect(path)) as db:
                self.assertEqual(db.execute("SELECT rating,streak_band FROM puzzles ORDER BY puzzle_key").fetchall(),
                                 [(row[0], streak_band(row[0])) for row in db.execute("SELECT rating FROM puzzles ORDER BY puzzle_key")])

    def test_upgrade_rejects_partial_band_index(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "partial.sqlite3"
            self.legacy_catalog(path, version=2)
            with closing(sqlite3.connect(path)) as db, db:
                db.execute("ALTER TABLE puzzles ADD COLUMN streak_band INTEGER DEFAULT -1")
                db.execute("CREATE INDEX puzzles_streak_band ON puzzles(streak_band,random_order,puzzle_key) "
                           "WHERE streak_band=0")
            before = path.read_bytes()
            with self.assertRaisesRegex(ValueError, "Malformed streak band index"):
                upgrade_catalog(path)
            self.assertEqual(path.read_bytes(), before)

    def test_upgrade_refuses_sqlite_sidecars(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "v2.sqlite3"
            self.legacy_catalog(path, version=2)
            before = path.read_bytes()
            for suffix in ("-wal", "-shm", "-journal"):
                sidecar = Path(str(path) + suffix)
                sidecar.write_bytes(b"do not delete")
                with self.assertRaisesRegex(ValueError, "SQLite sidecar exists"):
                    upgrade_catalog(path)
                self.assertEqual(path.read_bytes(), before)
                self.assertEqual(sidecar.read_bytes(), b"do not delete")
                sidecar.unlink()

    def test_failed_upgrade_preserves_original(self):
        with tempfile.TemporaryDirectory() as folder:
            path = Path(folder) / "legacy.sqlite3"
            self.legacy_catalog(path)
            original = path.read_bytes()
            with patch("tools.upgrade_puzzle_db.random_order", side_effect=ValueError("injected failure")):
                with self.assertRaisesRegex(ValueError, "injected failure"):
                    upgrade_catalog(path)
            self.assertEqual(path.read_bytes(), original)
            self.assertEqual(list(Path(folder).iterdir()), [path])
            with closing(sqlite3.connect(path)) as db, db:
                db.execute("PRAGMA user_version=999")
            original = path.read_bytes()
            with self.assertRaisesRegex(ValueError, "puzzle catalogs can be upgraded"):
                upgrade_catalog(path)
            self.assertEqual(path.read_bytes(), original)

    def test_builder_is_atomic_and_rejects_duplicates(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        with tempfile.TemporaryDirectory() as folder:
            output = Path(folder) / "puzzles.sqlite3"
            write_database([row], output)
            before = output.read_bytes()
            with self.assertRaises(sqlite3.IntegrityError):
                write_database([row, row], output)
            self.assertEqual(output.read_bytes(), before)
            self.assertEqual(list(Path(folder).iterdir()), [output])
            with closing(sqlite3.connect(output)) as db:
                self.assertEqual(db.execute("PRAGMA application_id").fetchone()[0], APPLICATION_ID)
                self.assertEqual(db.execute("PRAGMA user_version").fetchone()[0], SCHEMA_VERSION)
                self.assertEqual(db.execute("PRAGMA page_size").fetchone()[0], 4096)
                self.assertEqual(db.execute("PRAGMA integrity_check").fetchone()[0], "ok")

    @unittest.skipUnless(os.environ.get("POCKET_CHESS_FULL_TESTS") == "1", "100K fixture: explicitly opt in to full tests")
    def test_100k_mostly_seen_catalog(self):
        row = next(tsv_rows(ROOT / "data/sample.tsv"))
        with tempfile.TemporaryDirectory(dir=ROOT / "build") as folder:
            folder = Path(folder)
            catalog = folder / "large catalog #1.sqlite3"
            def rows():
                for i in range(100000):
                    # ID order differs from catalog order, exercising nonsequential history lookups.
                    yield [f"T{(i * 7919) % 100000:06}", row[1], row[2], str(800 + i % 2000), "fork short"]
            write_database(rows(), catalog)
            before = hashlib.sha256(catalog.read_bytes()).hexdigest()
            progress = folder / "progress.sqlite3"
            def run_runtime(arguments):
                # This fixture additionally covers the retained catalog/rating
                # query mode; default ID/unattempted browsing has fast C++ coverage.
                result = subprocess.run([str((ROOT / BINARY).resolve()), "--all-puzzles", "--order", "catalog", *arguments], cwd=ROOT,
                                        env=dict(os.environ, SDL_VIDEODRIVER="dummy"),
                                        capture_output=True, text=True, timeout=30)
                self.assertEqual(result.returncode, 0, result.stdout + result.stderr)
            if BINARY:
                # Initialize the real progress schema without a display or persistent user data.
                run_runtime(["--pack", str(catalog), "--progress", str(progress), "--software", "--smoke-test"])
            else:
                with closing(sqlite3.connect(progress)) as db, db:
                    db.execute("CREATE TABLE progress(puzzle_id TEXT PRIMARY KEY) WITHOUT ROWID")
            with closing(sqlite3.connect(progress)) as db, db:
                columns = len(db.execute("PRAGMA table_info(progress)").fetchall())
                if columns == 1:
                    db.executemany("INSERT INTO progress VALUES (?)", ((f"T{(i * 7919) % 100000:06}",) for i in range(99999)))
                else:
                    db.executemany("INSERT OR REPLACE INTO progress VALUES (?, 1, 0, 0, NULL)",
                                   ((f"T{(i * 7919) % 100000:06}",) for i in range(99999)))
                db.execute("ATTACH DATABASE ? AS catalog", (catalog.as_uri() + "?mode=ro",))
                db.execute("PRAGMA main.cache_size=-1024")
                db.execute("PRAGMA catalog.cache_size=-4096")
                sql = ("SELECT p.puzzle_key FROM catalog.puzzles p WHERE p.puzzle_key>? "
                       "AND NOT EXISTS(SELECT 1 FROM main.progress s WHERE s.puzzle_id=p.id) "
                       "ORDER BY p.puzzle_key LIMIT 1")
                plan = " ".join(str(row) for row in db.execute("EXPLAIN QUERY PLAN " + sql, (0,)))
                self.assertIn("SEARCH p USING INTEGER PRIMARY KEY", plan)
                self.assertIn("SEARCH s USING PRIMARY KEY", plan)
                self.assertNotIn("TEMP B-TREE", plan)
                start = time.monotonic()
                self.assertEqual(db.execute(sql, (0,)).fetchone()[0], 100000)
                elapsed = time.monotonic() - start
                theme_plan = " ".join(str(row) for row in db.execute(
                    "EXPLAIN QUERY PLAN SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes "
                    "FROM catalog.puzzle_themes t JOIN catalog.puzzles p ON p.puzzle_key=t.puzzle_key "
                    "WHERE t.theme=? AND t.rating BETWEEN ? AND ? AND (t.rating,t.puzzle_key)>(?,?) "
                    "ORDER BY t.rating,t.puzzle_key LIMIT 1", ("fork", 800, 1600, 800, 0)))
                self.assertIn("PRIMARY KEY", theme_plan)
                self.assertNotIn("TEMP B-TREE", theme_plan)
                rating_plan = " ".join(str(row) for row in db.execute(
                    "EXPLAIN QUERY PLAN SELECT p.puzzle_key,p.id,p.fen,p.moves,p.rating,p.themes "
                    "FROM catalog.puzzles p WHERE p.rating BETWEEN ? AND ? AND (p.rating,p.puzzle_key)>(?,?) "
                    "ORDER BY p.rating,p.puzzle_key LIMIT 1", (800, 1600, 800, 0)))
                self.assertIn("puzzles_rating", rating_plan)
                self.assertNotIn("TEMP B-TREE", rating_plan)
            if BINARY:
                replay = folder / "last.replay"
                replay.write_text(f"expect puzzle T{(99999 * 7919) % 100000:06}\nexpect query-sort false\n")
                run_runtime(["--pack", str(catalog), "--progress", str(progress), "--unseen",
                             "--software", "--replay", str(replay)])
                replay.write_text(f"expect puzzle T{(1200 * 7919) % 100000:06}\nexpect query-sort false\n"
                                  f"button rightshoulder\nbutton rightshoulder\nexpect puzzle T{(3200 * 7919) % 100000:06}\n")
                for extra in ([], ["--theme", "fork"]):
                    run_runtime(["--pack", str(catalog), "--progress", str(progress), "--seen", "--min-rating", "2000",
                                 "--max-rating", "3000", *extra, "--software", "--replay", str(replay)])
            self.assertEqual(hashlib.sha256(catalog.read_bytes()).hexdigest(), before)
            print(f"100K catalog ({catalog.stat().st_size / 1048576:.1f} MiB) / 99,999 seen: "
                  f"indexed unseen query {elapsed:.3f}s (host/VM, not SD benchmark)")
