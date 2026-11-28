#!/usr/bin/env python3
"""Explicit opt-in enriched nested export checks against a local archive (no download)."""
import argparse
from collections import Counter
from contextlib import closing
import json
from pathlib import Path
import sqlite3
import time

if __package__:
    from .puzzle_pipeline import DEFAULT_MAX_RD, DEFAULT_SOURCE, SamplingPlan, process_multiple
else:
    from puzzle_pipeline import DEFAULT_MAX_RD, DEFAULT_SOURCE, SamplingPlan, process_multiple


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=DEFAULT_SOURCE)
    parser.add_argument("--output-dir", type=Path, default=Path("build/pipeline-sampling"))
    parser.add_argument("--min-popularity", type=int, default=80)
    parser.add_argument("--max-rd", "--max_rd", type=int, default=DEFAULT_MAX_RD)
    parser.add_argument("--seed", type=int, default=2026)
    parser.add_argument("--sizes", type=int, nargs="+", default=[5000, 10000, 50000, 100000, 500000, 1000000])
    args = parser.parse_args()
    sizes = sorted(set(args.sizes))
    if any(size < 1 for size in sizes):
        parser.error("export sizes must be positive")
    if args.max_rd < 0:
        parser.error("--max-rd must be non-negative")
    args.output_dir.mkdir(parents=True, exist_ok=True)
    started = time.monotonic()
    print("Counting normally filtered source...", flush=True)
    plan = SamplingPlan.census(args.source, args.min_popularity, args.max_rd)
    available = sum(plan.counts.values())
    if available < max(sizes):
        parser.error(f"only {available} filtered puzzles available; cannot test the requested exact base size")
    source_bins = Counter()
    for (difficulty, _), count in plan.counts.items():
        source_bins[difficulty] += count
    census_seconds = round(time.monotonic() - started, 3)
    print(f"Census: {available:,} puzzles; exporting one enriched nested family...", flush=True)
    started = time.monotonic()
    result = process_multiple(args.source, sizes, args.output_dir / "puzzles-{size}.sqlite3",
                              args.min_popularity, True, args.seed, max_rd=args.max_rd)
    result.update({"source": str(args.source), "min_popularity": args.min_popularity,
                   "seed": args.seed, "census_seconds": census_seconds,
                   "export_seconds": round(time.monotonic() - started, 3)})
    normal_bins = result["normal_difficulty_counts"]
    if result["normal_largest_puzzles"] != sizes[-1]:
        raise AssertionError("Incorrect normal largest sample size")
    for difficulty, count in source_bins.items():
        if abs(normal_bins.get(difficulty, 0) * available - count * sizes[-1]) >= available:
            raise AssertionError("Normal sample difficulty proportions drifted by at least one puzzle")
    if result["enriched_puzzles"] != sizes[-1] + sum(b["added"] for b in result["supplemental"]["bands"]):
        raise AssertionError("Incorrect supplemental total")

    parent = None
    parent_bins, parent_tags, parent_count = {}, {}, 0
    for entry in reversed(result["exports"]):
        path = Path(entry["output"])
        expected = result["enriched_puzzles"] if entry["limit"] == sizes[-1] else entry["limit"]
        with closing(sqlite3.connect(path.resolve().as_uri() + "?mode=ro", uri=True)) as db:
            count, unique = db.execute("SELECT count(*),count(DISTINCT id) FROM puzzles").fetchone()
            if (count, unique) != (expected, expected):
                raise AssertionError("Incorrect enriched/child row or unique ID count")
            if db.execute("PRAGMA integrity_check").fetchone()[0] != "ok":
                raise AssertionError("SQLite integrity failure")
            if db.execute("PRAGMA foreign_key_check").fetchone() is not None:
                raise AssertionError("SQLite theme foreign-key failure")
            sample_bins = dict(db.execute("SELECT rating / 250,count(*) FROM puzzles GROUP BY rating / 250"))
            sample_tags = dict(db.execute("SELECT theme,count(*) FROM puzzle_themes GROUP BY theme"))
            if parent is not None:
                db.execute("ATTACH DATABASE ? AS parent", (parent.resolve().as_uri() + "?mode=ro",))
                if db.execute("SELECT 1 FROM puzzles p WHERE NOT EXISTS "
                              "(SELECT 1 FROM parent.puzzles q WHERE q.id=p.id) LIMIT 1").fetchone():
                    raise AssertionError("Child is not contained in parent")
                for difficulty, population in parent_bins.items():
                    if abs(sample_bins.get(difficulty, 0) * parent_count - population * count) >= parent_count:
                        raise AssertionError("Child difficulty proportions drifted by at least one puzzle from parent")
        tag_errors = {tag: abs(sample_tags.get(tag, 0) / count - population / parent_count)
                      for tag, population in parent_tags.items()} if parent is not None else {}
        worst_tag = max(tag_errors, key=tag_errors.get, default=None)
        if tag_errors.get(worst_tag, 0) > 0.005:
            raise AssertionError(f"Child tag prevalence drift exceeds 0.5 percentage points: {worst_tag}")
        entry.update({"bytes": path.stat().st_size, "difficulty_counts": sample_bins,
                      "max_parent_tag_error_percentage_points": tag_errors.get(worst_tag, 0) * 100})
        parent, parent_bins, parent_tags, parent_count = path, sample_bins, sample_tags, count
        print(f"PASS {count:,}: {path}", flush=True)
    (args.output_dir / "report.json").write_text(json.dumps(result, indent=2) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
