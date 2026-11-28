#!/usr/bin/env python3
"""Atomically upgrade exported v1–v3 puzzle catalogs (host only)."""
import argparse
from contextlib import closing
from pathlib import Path
import sqlite3
import tempfile

if __package__:
    from .puzzle_db import APPLICATION_ID, SCHEMA_VERSION, add_picker_index, add_streak_bands, random_order
else:
    from puzzle_db import APPLICATION_ID, SCHEMA_VERSION, add_picker_index, add_streak_bands, random_order


def upgrade_catalog(path):
    """Preserve puzzle content/keys and the original file on any migration error."""
    path = Path(path)
    if path.is_symlink():
        raise ValueError("Select the catalog itself, not a symlink")
    # Replacing a main file must not leave it paired with an old WAL/journal.
    # Catalogs are offline/read-only in normal use; never delete sidecars here.
    for suffix in ("-wal", "-shm", "-journal"):
        sidecar = Path(str(path) + suffix)
        if sidecar.exists() and sidecar.stat().st_size:
            raise ValueError(f"Close/recover the catalog before upgrading; SQLite sidecar exists: {sidecar}")
    with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)) as source:
        if source.execute("PRAGMA application_id").fetchone()[0] != APPLICATION_ID:
            raise ValueError("Not a puzzle catalog")
        version = source.execute("PRAGMA user_version").fetchone()[0]
        if version == SCHEMA_VERSION:
            return False
        if version not in (1, 2, 3):
            raise ValueError("Only v1–v3 puzzle catalogs can be upgraded")
        # Check the input before copying; never rebuild from a lossy five-column export.
        source.execute("SELECT puzzle_key,id,fen,moves,rating,themes FROM puzzles LIMIT 0")
        if version >= 2:
            source.execute("SELECT random_order,puzzle_key FROM puzzles INDEXED BY puzzles_random LIMIT 0")
        if version >= 3:
            source.execute("SELECT streak_band,puzzle_key FROM puzzles INDEXED BY puzzles_streak_band LIMIT 0")
        if source.execute("PRAGMA integrity_check").fetchone()[0] != "ok":
            raise ValueError("Catalog integrity check failed")
        with tempfile.TemporaryDirectory(prefix=".pocket-db-upgrade-", dir=path.parent) as folder:
            temporary = Path(folder) / "catalog.sqlite3"
            with closing(sqlite3.connect(temporary)) as target:
                source.backup(target)
                target.execute("PRAGMA cache_size=-8192")
                with target:
                    target.execute("BEGIN IMMEDIATE")
                    if version == 1:
                        target.execute("ALTER TABLE puzzles ADD COLUMN random_order INTEGER NOT NULL "
                                       "DEFAULT 0 CHECK(random_order >= 0)")
                        cursor = 0
                        while True:
                            rows = target.execute("SELECT puzzle_key,id FROM puzzles WHERE puzzle_key>? "
                                                  "ORDER BY puzzle_key LIMIT 1024", (cursor,)).fetchall()
                            if not rows:
                                break
                            target.executemany("UPDATE puzzles SET random_order=? WHERE puzzle_key=?",
                                               ((random_order(puzzle_id), key) for key, puzzle_id in rows))
                            cursor = rows[-1][0]
                        target.execute("CREATE INDEX puzzles_random ON puzzles(random_order,puzzle_key)")
                    if version < 3:
                        add_streak_bands(target)
                    add_picker_index(target)
                    target.execute(f"PRAGMA user_version={SCHEMA_VERSION}")
                    target.execute("ANALYZE")
                if target.execute("PRAGMA integrity_check").fetchone()[0] != "ok":
                    raise ValueError("Upgraded catalog integrity check failed")
            temporary.chmod(path.stat().st_mode & 0o777)
            temporary.replace(path)
    return True


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("catalogs", type=Path, nargs="+")
    args = parser.parse_args()
    for path in args.catalogs:
        changed = upgrade_catalog(path)
        print(f"{'Upgraded' if changed else 'Already current'}: {path}")


if __name__ == "__main__":
    main()
