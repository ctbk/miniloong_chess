#!/usr/bin/env python3
"""Build the deterministic one-puzzle catalog used by real-engine replays."""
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
    rows = iter(tsv_rows(args.source))
    try:
        first = next(rows)
    except StopIteration as error:
        raise ValueError("Puzzle fixture source is empty") from error
    if first[0] != "00sHx":
        raise ValueError("Engine replay fixture expects 00sHx as the first sample puzzle")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    count = write_database(iter((first,)), args.output)
    print(f"Wrote {count} engine replay puzzle to {args.output}")


if __name__ == "__main__":
    main()
