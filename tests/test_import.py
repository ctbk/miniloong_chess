import csv
from pathlib import Path
import tempfile
import unittest
import sqlite3
from contextlib import closing
from tools import import_puzzles as importer
from tools.puzzle_db import SCHEMA_VERSION, random_order


class ImportTests(unittest.TestCase):
    def test_filter_and_limit(self):
        with tempfile.TemporaryDirectory() as folder:
            source, output = Path(folder) / "in.csv", Path(folder) / "out.sqlite3"
            with source.open("w", newline="") as f:
                writer = csv.writer(f)
                writer.writerow(["PuzzleId", "FEN", "Moves", "Rating", "Themes", "DailyDate"])
                writer.writerow(["one", "fen", "e2e4 e7e5", 900, "fork short", ""])
                writer.writerow(["two", "fen", "e2e4 e7e5", 1500, "mate short", ""])
                writer.writerow(["three", "fen", "e2e4 e7e5", 1500, "mate short", ""])
            self.assertEqual(importer.import_pack(source, output, 1, 1000, 2000, "mate"), 1)
            with closing(sqlite3.connect(output)) as db:
                self.assertEqual(db.execute("SELECT id FROM puzzles").fetchall(), [("two",)])
                self.assertEqual(db.execute("PRAGMA user_version").fetchone()[0], SCHEMA_VERSION)
                self.assertEqual(db.execute("SELECT random_order FROM puzzles").fetchone()[0], random_order("two"))
                self.assertEqual([row[2] for row in db.execute("PRAGMA index_info(puzzles_random)")],
                                 ["random_order", "puzzle_key"])
                self.assertEqual(db.execute("SELECT theme FROM puzzle_themes ORDER BY theme").fetchall(),
                                 [("mate",), ("short",)])

    def test_bad_input_preserves_existing_pack(self):
        with tempfile.TemporaryDirectory() as folder:
            source, output = Path(folder) / "in.csv", Path(folder) / "out.sqlite3"
            source.write_text("invalid\n")
            output.write_text("existing")
            with self.assertRaises(ValueError):
                importer.import_pack(source, output)
            self.assertEqual(output.read_text(), "existing")
