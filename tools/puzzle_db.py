"""Host-only SQLite catalog builder. Runtime catalogs are never edited in place."""
from pathlib import Path
import hashlib
import re
import sqlite3
import tempfile

APPLICATION_ID = 0x5043505A
SCHEMA_VERSION = 4

# Shared with the runtime: lower inclusive, upper exclusive, run quota.
STREAK_BANDS = tuple(tuple(map(int, re.fullmatch(
    r"STREAK_BAND\((\d+), (\d+), (\d+)\)", line).groups()))
    for line in (Path(__file__).resolve().parents[1] / "src/streak_bands.def").read_text().splitlines())


def streak_band(rating):
    return next((i for i, (low, high, _) in enumerate(STREAK_BANDS) if low <= rating < high), -1)


def add_streak_bands(connection):
    """Populate the derived band and index, including pre-v3 experimental copies."""
    if not any(row[1] == "streak_band" for row in connection.execute("PRAGMA table_info(puzzles)")):
        connection.execute("ALTER TABLE puzzles ADD COLUMN streak_band INTEGER NOT NULL DEFAULT -1 "
                           f"CHECK(streak_band BETWEEN -1 AND {len(STREAK_BANDS)-1})")
    expression = "CASE " + " ".join(
        f"WHEN rating>={low} AND rating<{high} THEN {i}"
        for i, (low, high, _) in enumerate(STREAK_BANDS)) + " ELSE -1 END"
    connection.execute("UPDATE puzzles SET streak_band=" + expression)
    connection.execute("CREATE INDEX IF NOT EXISTS puzzles_streak_band "
                       "ON puzzles(streak_band,random_order,puzzle_key)")
    index = next(row for row in connection.execute("PRAGMA index_list(puzzles)") if row[1] == "puzzles_streak_band")
    if index[4] or [row[2] for row in connection.execute("PRAGMA index_info(puzzles_streak_band)")] != [
            "streak_band", "random_order", "puzzle_key"]:
        raise ValueError("Malformed streak band index")


def random_order(puzzle_id):
    """Reproducible, uniformly spread 63-bit shuffle key, independent of row order."""
    digest = hashlib.blake2b(puzzle_id.encode("utf-8"), digest_size=8, person=b"pocket-shuffle").digest()
    return int.from_bytes(digest, "big") & ((1 << 63) - 1)

SCHEMA = f"""
CREATE TABLE puzzles (
    puzzle_key INTEGER PRIMARY KEY CHECK(puzzle_key > 0),
    id TEXT NOT NULL UNIQUE CHECK(length(id) > 0),
    fen TEXT NOT NULL CHECK(length(fen) > 0),
    moves TEXT NOT NULL,
    rating INTEGER NOT NULL CHECK(rating BETWEEN 0 AND 4000),
    themes TEXT NOT NULL,
    random_order INTEGER NOT NULL CHECK(random_order >= 0),
    streak_band INTEGER NOT NULL CHECK(streak_band BETWEEN -1 AND {len(STREAK_BANDS)-1})
);
CREATE TABLE puzzle_themes (
    theme TEXT NOT NULL,
    rating INTEGER NOT NULL,
    puzzle_key INTEGER NOT NULL REFERENCES puzzles(puzzle_key),
    PRIMARY KEY(theme, rating, puzzle_key)
) WITHOUT ROWID;
"""


def add_picker_index(connection):
    """Materialize rating counts and exact theme membership, one bitmap at a time."""
    connection.execute("CREATE TABLE picker_ratings (rating INTEGER PRIMARY KEY CHECK(rating BETWEEN 0 AND 4000), "
                       "puzzle_count INTEGER NOT NULL CHECK(puzzle_count > 0))")
    # A separate covering token index lets SQLite find a row without probing other themes' BLOBs.
    connection.execute("CREATE TABLE picker_themes (theme TEXT NOT NULL PRIMARY KEY CHECK(length(theme) > 0), "
                       "bits BLOB NOT NULL CHECK(typeof(bits)='blob'))")
    connection.execute("CREATE TEMP TABLE picker_positions (puzzle_key INTEGER PRIMARY KEY, "
                       "rating INTEGER NOT NULL CHECK(typeof(rating)='integer' AND rating BETWEEN 0 AND 4000), "
                       "position INTEGER NOT NULL)")
    connection.execute("INSERT INTO temp.picker_positions SELECT puzzle_key,rating,"
                       "row_number() OVER (ORDER BY rating,puzzle_key)-1 FROM puzzles")
    connection.execute("INSERT INTO picker_ratings SELECT rating,count(*) FROM puzzles GROUP BY rating")
    count = connection.execute("SELECT coalesce(sum(puzzle_count),0) FROM picker_ratings").fetchone()[0]
    if not count:
        raise ValueError("No matching puzzles")
    # The theme-leading primary key streams each theme in rating/key order.
    current = None
    for theme, rating, actual, position in connection.execute(
            "SELECT t.theme,t.rating,p.rating,p.position FROM puzzle_themes t "
            "LEFT JOIN temp.picker_positions p ON p.puzzle_key=t.puzzle_key ORDER BY t.theme,t.rating,t.puzzle_key"):
        if position is None or rating != actual:
            raise ValueError("Inconsistent catalog theme rating or puzzle key")
        if theme != current:
            if current is not None:
                connection.execute("INSERT INTO picker_themes VALUES (?,?)", (current, bits))
            current, bits = theme, bytearray((count + 7) // 8)
        bits[position // 8] |= 1 << (position % 8)
    if current is not None:
        connection.execute("INSERT INTO picker_themes VALUES (?,?)", (current, bits))
    connection.execute("DROP TABLE temp.picker_positions")


def tsv_rows(source):
    with Path(source).open(encoding="utf-8") as stream:
        for line in stream:
            if line.strip():
                yield line.rstrip("\r\n").split("\t")


def write_database(rows, output):
    """Stream rows into an atomically replaced DB; preserve output on any error.

    Structural validation happens here. The C++ --validate-db command checks FENs
    and every move with the production chess library before a pack is deployed.
    """
    output = Path(output)
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(prefix=".pocket-db-", dir=output.parent) as folder:
        temporary = Path(folder) / "catalog.sqlite3"
        connection = sqlite3.connect(temporary)
        try:
            connection.execute("PRAGMA page_size=4096")
            connection.execute("PRAGMA journal_mode=DELETE")
            connection.execute("PRAGMA synchronous=FULL")
            connection.execute("PRAGMA foreign_keys=ON")
            connection.execute("PRAGMA cache_size=-8192")
            connection.executescript(SCHEMA)
            count = 0
            with connection:
                for row in rows:
                    if len(row) != 5 or any(not isinstance(value, str) for value in row):
                        raise ValueError("Expected ID, FEN, moves, rating, themes")
                    if any(any(c in value for c in "\t\r\n\0") for value in row):
                        raise ValueError("Unexpected control character in puzzle")
                    puzzle_id, fen, moves, rating, themes = row
                    rating = int(rating)
                    if not puzzle_id or not fen or not 0 <= rating <= 4000:
                        raise ValueError("Invalid puzzle ID, FEN, or rating")
                    if len(moves.split()) < 2:
                        raise ValueError("Puzzle missing setup or solution")
                    count += 1
                    connection.execute("INSERT INTO puzzles VALUES (?, ?, ?, ?, ?, ?, ?, ?)",
                                       (count, puzzle_id, fen, moves, rating, themes, random_order(puzzle_id), streak_band(rating)))
                    connection.executemany("INSERT INTO puzzle_themes VALUES (?, ?, ?)",
                                           ((theme, rating, count) for theme in sorted(set(themes.split()))))
                if not count:
                    raise ValueError("No matching puzzles")
                connection.execute("CREATE INDEX puzzles_rating ON puzzles(rating, puzzle_key)")
                connection.execute("CREATE INDEX puzzles_random ON puzzles(random_order, puzzle_key)")
                connection.execute("CREATE INDEX puzzles_streak_band ON puzzles(streak_band,random_order,puzzle_key)")
                add_picker_index(connection)
                connection.execute(f"PRAGMA application_id={APPLICATION_ID}")
                connection.execute(f"PRAGMA user_version={SCHEMA_VERSION}")
                connection.execute("ANALYZE")
            if connection.execute("PRAGMA integrity_check").fetchone()[0] != "ok":
                raise ValueError("Catalog integrity check failed")
        finally:
            connection.close()
        temporary.replace(output)
    return count
