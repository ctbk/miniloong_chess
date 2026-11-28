#!/usr/bin/env python3
"""Build a SQLite puzzle catalog from a five-column TSV (e.g. data/sample.tsv)."""
import argparse
from pathlib import Path
if __package__:
    from .puzzle_db import tsv_rows, write_database
else:
    from puzzle_db import tsv_rows, write_database


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("source", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    if args.source.resolve() == args.output.resolve():
        raise ValueError("Input and output must differ")
    count = write_database(tsv_rows(args.source), args.output)
    print(f"Wrote {count} puzzles to {args.output}")


if __name__ == "__main__":
    main()
