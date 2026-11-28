#!/usr/bin/env python3
"""Host-only progress backup/restore; never migrate or recalculate history."""
import argparse
from contextlib import closing
import os
from pathlib import Path
import sqlite3
import sys
import time

HISTORY_ID = 0x50435052


def default_progress_path(environ=None, platform=None):
    env = os.environ if environ is None else environ
    platform = sys.platform if platform is None else platform
    if env.get("USERDATA_PATH"):
        root = Path(env["USERDATA_PATH"]) / "PocketChess"
    elif env.get("SHARED_USERDATA_PATH"):
        root = Path(env["SHARED_USERDATA_PATH"]) / "PocketChess"
    elif env.get("XDG_DATA_HOME"):
        root = Path(env["XDG_DATA_HOME"]) / "pocket-chess"
    elif env.get("HOME"):
        root = Path(env["HOME"]) / ("Library/Application Support/PocketChess" if platform == "darwin"
                                    else ".local/share/pocket-chess")
    else:
        raise ValueError("Set PROGRESS, USERDATA_PATH, SHARED_USERDATA_PATH, XDG_DATA_HOME, or HOME")
    return root / "progress.sqlite3"


def readonly(path):
    return sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True, timeout=5)


def validate(db):
    if db.execute("PRAGMA application_id").fetchone()[0] != HISTORY_ID:
        raise ValueError("Not a Pocket Chess progress database")
    if db.execute("PRAGMA integrity_check").fetchone() != ("ok",):
        raise ValueError("Progress database failed integrity checking")


def copy_progress(source, destination, timeout=5):
    source, destination = Path(source).expanduser(), Path(destination).expanduser()
    if source.resolve() == destination.resolve() or (
            source.exists() and destination.exists() and source.samefile(destination)):
        raise ValueError("Progress and backup must be different files")
    if not source.is_file():
        raise ValueError(f"Source progress file does not exist: {source}")
    with closing(readonly(source)) as src:
        validate(src)  # Reject missing/corrupt/catalog inputs before touching the destination.
        if destination.exists():
            with closing(readonly(destination)) as existing:
                validate(existing)
        destination.parent.mkdir(parents=True, exist_ok=True)
        deadline = time.monotonic() + timeout

        def progress(status, remaining, total):
            if status != sqlite3.SQLITE_DONE and time.monotonic() >= deadline:
                raise TimeoutError("Progress copy timed out; close the app and retry")

        # SQLite performs a consistent snapshot and an atomic destination write,
        # including when the source has a live WAL or the destination has a journal.
        with closing(sqlite3.connect(destination, timeout=timeout)) as dst:
            dst.execute("PRAGMA synchronous=FULL")
            src.backup(dst, pages=256, progress=progress, sleep=0.01)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("operation", choices=("backup", "restore"))
    parser.add_argument("--progress", default="", help="override the app's default progress location")
    parser.add_argument("--backup", default="", help="default: progress.backup.sqlite3 beside progress")
    args = parser.parse_args()
    try:
        if args.progress == ":memory:" or args.backup == ":memory:":
            raise ValueError("In-memory history cannot be backed up or restored by this tool")
        progress = Path(args.progress).expanduser() if args.progress else default_progress_path()
        backup = Path(args.backup).expanduser() if args.backup else progress.with_name(progress.stem + ".backup.sqlite3")
        source, destination = (progress, backup) if args.operation == "backup" else (backup, progress)
        copy_progress(source, destination)
    except (OSError, ValueError, sqlite3.Error, TimeoutError) as error:
        parser.exit(1, f"error: {error}\n")
    print(f"{'Backed up' if args.operation == 'backup' else 'Restored'} progress: {source} -> {destination}")


if __name__ == "__main__":
    main()
