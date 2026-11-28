from contextlib import closing
from pathlib import Path
import sqlite3
import subprocess
import tempfile
import unittest

from tools.progress_backup import HISTORY_ID, copy_progress, default_progress_path

ROOT = Path(__file__).resolve().parents[1]


class ProgressBackupTests(unittest.TestCase):
    def history(self, path, value):
        with closing(sqlite3.connect(path)) as db:
            db.execute(f"PRAGMA application_id={HISTORY_ID}")
            db.execute("PRAGMA user_version=9")
            for table in ("progress", "activity", "player_state", "preferences"):
                db.execute(f"CREATE TABLE {table}(value TEXT)")
                db.execute(f"INSERT INTO {table} VALUES(?)", (value,))
            db.commit()

    def value(self, path):
        with closing(sqlite3.connect(path)) as db:
            self.assertEqual(db.execute("PRAGMA application_id").fetchone()[0], HISTORY_ID)
            self.assertEqual(db.execute("PRAGMA user_version").fetchone()[0], 9)
            return db.execute("SELECT value FROM progress").fetchone()[0]

    def test_default_path_matches_runtime_precedence(self):
        env = {"HOME": "/home/player"}
        self.assertEqual(default_progress_path(env, "darwin"), Path("/home/player/Library/Application Support/PocketChess/progress.sqlite3"))
        self.assertEqual(default_progress_path(env, "linux"), Path("/home/player/.local/share/pocket-chess/progress.sqlite3"))
        env["XDG_DATA_HOME"] = "/xdg"
        self.assertEqual(default_progress_path(env), Path("/xdg/pocket-chess/progress.sqlite3"))
        env["SHARED_USERDATA_PATH"] = "/shared"
        self.assertEqual(default_progress_path(env), Path("/shared/PocketChess/progress.sqlite3"))
        env["USERDATA_PATH"] = "/userdata"
        self.assertEqual(default_progress_path(env), Path("/userdata/PocketChess/progress.sqlite3"))
        with self.assertRaises(ValueError):
            default_progress_path({})

    def test_backup_overwrite_and_restore_all_contents(self):
        with tempfile.TemporaryDirectory() as folder:
            current, backup = Path(folder) / "progress.sqlite3", Path(folder) / "progress.backup.sqlite3"
            self.history(current, "original")
            copy_progress(current, backup)
            self.assertEqual(self.value(backup), "original")
            with closing(sqlite3.connect(current)) as src, closing(sqlite3.connect(backup)) as dst:
                self.assertEqual(list(src.iterdump()), list(dst.iterdump()))
            with closing(sqlite3.connect(current)) as db:
                db.execute("UPDATE progress SET value='changed'")
                db.commit()
            copy_progress(backup, current)
            self.assertEqual(self.value(current), "original")
            with closing(sqlite3.connect(current)) as db:
                db.execute("UPDATE progress SET value='new backup'")
                db.commit()
            copy_progress(current, backup)
            self.assertEqual(self.value(backup), "new backup")

    def test_live_wal_snapshot_and_restore_to_new_location(self):
        with tempfile.TemporaryDirectory() as folder:
            current, backup = Path(folder) / "current.sqlite3", Path(folder) / "backup.sqlite3"
            self.history(current, "original")
            with closing(sqlite3.connect(current)) as writer:
                writer.execute("PRAGMA journal_mode=WAL")
                writer.execute("UPDATE progress SET value='committed in WAL'")
                writer.commit()
                writer.execute("UPDATE progress SET value='uncommitted'")
                copy_progress(current, backup)
                self.assertEqual(self.value(backup), "committed in WAL")
                writer.rollback()
            restored = Path(folder) / "new location/progress.sqlite3"
            copy_progress(backup, restored)
            self.assertEqual(self.value(restored), "committed in WAL")

    def test_invalid_missing_and_identical_paths_are_safe(self):
        with tempfile.TemporaryDirectory() as folder:
            current, other = Path(folder) / "current.sqlite3", Path(folder) / "other.sqlite3"
            self.history(current, "keep")
            with self.assertRaises(ValueError):
                copy_progress(current, current)
            alias = Path(folder) / "alias.sqlite3"
            alias.symlink_to(current)
            with self.assertRaises(ValueError):
                copy_progress(current, alias)
            with self.assertRaises(ValueError):
                copy_progress(other, current)
            other.write_bytes(b"not SQLite")
            with self.assertRaises(sqlite3.Error):
                copy_progress(other, current)
            self.assertEqual(self.value(current), "keep")
            with self.assertRaises(sqlite3.Error):
                copy_progress(current, other)
            self.assertEqual(other.read_bytes(), b"not SQLite")

    def test_cli_rejects_bad_arguments_and_memory_history(self):
        tool = ROOT / "tools/progress_backup.py"
        for arguments in (("invalid",), ("backup", "--progress", ":memory:"),
                          ("restore", "--backup", ":memory:")):
            result = subprocess.run(["python3", tool, *arguments], cwd=ROOT,
                                    capture_output=True, text=True, timeout=10)
            self.assertNotEqual(result.returncode, 0)
        result = subprocess.run(["python3", tool, "backup", "--unknown"], cwd=ROOT,
                                capture_output=True, text=True, timeout=10)
        self.assertNotEqual(result.returncode, 0)

    def test_locked_restore_times_out_without_changing_history(self):
        with tempfile.TemporaryDirectory() as folder:
            current, backup = Path(folder) / "current.sqlite3", Path(folder) / "backup.sqlite3"
            self.history(current, "current")
            self.history(backup, "backup")
            with closing(sqlite3.connect(current)) as writer:
                writer.execute("BEGIN IMMEDIATE")
                writer.execute("UPDATE progress SET value='not committed'")
                with self.assertRaises(TimeoutError):
                    copy_progress(backup, current, timeout=0.05)
                writer.rollback()
            self.assertEqual(self.value(current), "current")

    def test_make_targets_with_paths_containing_spaces(self):
        with tempfile.TemporaryDirectory() as folder:
            current = Path(folder) / "current progress.sqlite3"
            backup = current.with_name("current progress.backup.sqlite3")
            self.history(current, "saved")
            subprocess.run(["make", "backup-progress", f"PROGRESS={current}"], cwd=ROOT,
                           capture_output=True, text=True, check=True, timeout=10)
            self.assertEqual(self.value(backup), "saved")
            with closing(sqlite3.connect(current)) as db:
                db.execute("UPDATE progress SET value='changed'")
                db.commit()
            subprocess.run(["make", "restore-progress", f"PROGRESS={current}", f"PROGRESS_BACKUP={backup}"], cwd=ROOT,
                           capture_output=True, text=True, check=True, timeout=10)
            self.assertEqual(self.value(current), "saved")
