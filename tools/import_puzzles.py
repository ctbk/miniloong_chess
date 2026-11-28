#!/usr/bin/env python3
"""Stream a Lichess CSV (or .csv.zst) into an indexed SQLite puzzle catalog."""
import argparse
import csv
import io
from contextlib import contextmanager
from pathlib import Path
if __package__:
    from .puzzle_db import write_database
else:
    from puzzle_db import write_database


@contextmanager
def open_csv(path):
    if path.suffix == ".zst":
        try:
            import zstandard
        except ImportError:
            raise SystemExit("Install host-only dependency: python3 -m pip install zstandard")
        with path.open("rb") as raw:
            with zstandard.ZstdDecompressor().stream_reader(raw) as stream:
                with io.TextIOWrapper(stream, encoding="utf-8", newline="") as text:
                    yield text
    else:
        with path.open(encoding="utf-8", newline="") as text:
            yield text


def import_pack(source, output, limit=1000, minimum=0, maximum=4000, theme=None):
    if limit < 1 or minimum < 0 or maximum > 4000 or minimum > maximum:
        raise ValueError("Invalid limit or rating interval")
    if source.resolve() == output.resolve():
        raise ValueError("Input and output must differ")
    def matching_rows():
        count = 0
        with open_csv(source) as stream:
            rows = csv.DictReader(stream)
            required = {"PuzzleId", "FEN", "Moves", "Rating", "Themes"}
            if not required.issubset(rows.fieldnames or []):
                raise ValueError("Missing required Lichess CSV columns")
            for row in rows:
                rating = int(row["Rating"])
                if not minimum <= rating <= maximum:
                    continue
                if theme and theme not in row["Themes"].split():
                    continue
                fields = [row[k] for k in ("PuzzleId", "FEN", "Moves", "Rating", "Themes")]
                if any(any(c in value for c in "\t\r\n") for value in fields):
                    raise ValueError("Unexpected control character in puzzle")
                if len(row["Moves"].split()) < 2:
                    raise ValueError("Puzzle missing setup or solution")
                yield fields
                count += 1
                if count >= limit:
                    break
    return write_database(matching_rows(), output)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    parser.add_argument("--limit", type=int, default=1000)
    parser.add_argument("--min-rating", type=int, default=0)
    parser.add_argument("--max-rating", type=int, default=4000)
    parser.add_argument("--theme")
    args = parser.parse_args()
    count = import_pack(args.source, args.output, args.limit, args.min_rating, args.max_rating, args.theme)
    print(f"Wrote {count} puzzles to {args.output}")


if __name__ == "__main__":
    main()
